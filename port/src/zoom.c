/* Display modes and map zoom (docs/GOALS.md, "Display modes and map zoom").
 *
 * GWPORT_MODE selects how the level is shown; the canvas is the game's
 * screen (GraphicsScreenWidth x Height), which LbScreenPresent fits to the
 * window with sharp bilinear scaling:
 *   classic      640 x 480 (default)
 *   classicwide  480 rows, as wide as the desktop's aspect; the original
 *                panel covers the left side, everything scales together
 *   modern       540 rows at 1x (960 x 540 at 16:9: x2 = 1080p, x4 = 2160p),
 *                with map zoom steps 0.5 / 0.75 / 1 / 1.5 / 2 on the wheel.
 *
 * Zoom out (< 1x) renders a larger canvas (720 or 1080 rows); zoom in
 * (> 1x) shows a centred crop of the 540-row canvas. Steps change smoothly:
 * the crop rectangle is animated in the presenter. When the canvas grows,
 * the camera (MapDisplay::win, whole iso tiles) moves by half the growth so
 * the view keeps its centre; the part of that move that whole tiles cannot
 * make is taken up by the crop, which then animates to the full canvas.
 * When it shrinks, the crop first animates to exactly the part the smaller
 * canvas will show, then the canvas switches. So no step jumps.
 *
 * The side panel stays at the 540-row scale whatever the zoom: it is drawn
 * as a separate GUI layer (lbScreenView.gui_*) from the top-left of the
 * canvas. Its pixels are those of the panel rectangle (x < leftEdge,
 * y < 480) plus every pixel in GUI_W x 480 that differs from a snapshot
 * taken right after the map is drawn (the minimap ring and the info box
 * stick out over the map). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <SDL3/SDL.h>

#include "er.h"
#include "game.h"
#include "hook.h"
#include "trap.h"

#define MAP_DISPLAY   0x6cd70     /* the global MapDisplay */
#define MD_LEFT_EDGE  0x1d
#define ENGINE_BASE_X 0x84aac     /* Engine.BaseX / BaseY (win) */
#define ENGINE_BASE_Y 0x84ab0
#define GUI_W         192         /* the panel and what sticks out of it */
#define GUI_H         480
#define BASE_ROWS     540

enum { MODE_CLASSIC, MODE_CLASSICWIDE, MODE_MODERN };
static int mode;
static double aspect = 16.0 / 9.0;

static const float steps[] = { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f };
#define NSTEPS (int)(sizeof steps / sizeof steps[0])
#define STEP_1X 2
static int target = STEP_1X;

static int level_active;          /* the level canvas is on screen */
static int canvas_w, canvas_h;    /* the level canvas now */
static int pending_rows;          /* canvas switch after the next present */
static int shrink_rows;           /* switch once the crop reaches tgt */
static double cx, cy, cw, ch;     /* crop now (canvas pixels) */
/* The canvas has a margin of MARGIN_X / MARGIN_Y round the view, and the
 * crop's centre sits off_x / off_y from the canvas centre: the camera moves
 * in whole tiles (32 x 16 px), and a canvas switch keeps the screen's centre
 * exact (to a screen pixel) by moving the crop by what the tiles miss. */
#define MARGIN_X 32
#define MARGIN_Y 16
static double off_x, off_y;
static double tx, ty, tw, th;     /* crop target */
static uint64_t last_ns;

static uint8_t snap[GUI_W * GUI_H], mask[GUI_W * GUI_H];
/* The panel's shape past leftEdge (the minimap ring, the info box, the bars
 * stick out over the map), learnt during the level: a pixel that differs
 * from the map under it (snap) in SHAPE_IN frames in a row is panel; one the same
 * as the map for SHAPE_OUT frames in a row is not any more (what was drawn
 * once over the map, e.g. the panel's first draw filling its box, is not
 * learnt, and what was learnt by mistake goes). A panel pixel the same
 * colour as the map under it for a moment is not lost, and
 * the holes the shape encloses (the insides of the bars and the info box,
 * where the game leaves the map showing) are found by a fill from the
 * strip's open edges: what it cannot reach is a hole, shown black (mask
 * 2). The GUI layer gets its pixels from gui_px (a copy of the frame's top
 * left), and in the frame the panel's pixels past leftEdge are replaced by
 * the map under them, so the map layer, at another scale when zoomed, never
 * shows pieces of the panel. In-between pictures keep the last frame's. */
static uint8_t shape[GUI_W * GUI_H], region[GUI_W * GUI_H], gui_px[GUI_W * GUI_H];
static uint8_t shape_n[GUI_W * GUI_H];
/* learning frames since the shape was reset: until SHAPE_WARM, a pixel that
 * differs from the map in this frame is panel in this frame too, so the
 * panel is whole from a level's first frame (and fades in with it) */
static int shape_warm;
#define SHAPE_WARM 30   /* frames differing (not panel yet) or the same in a row (panel) */
#define SHAPE_IN 4
#define SHAPE_OUT 40
static int shape_le = -1, shape_dirty, in_tween;
static uint8_t *msg_buf;           /* the message layer (see zoom_msg_text) */
/* GWPORT_PANEL=fit (launcher Options, Panel): the side panel's 480 rows fill
 * the window's height (the GUI layer at area height / 480) instead of the
 * base scale (/ 540, the panel's original size next to the map's 540 rows).
 * It covers a little more of the map; the mouse follows the layer's scale
 * (lb_sdl_window_to_screen). */
static int panel_fit;
static int rad_valid;   /* the minimap layer holds this level's minimap */
static int snap_fresh;   /* the map snapshot was taken since the last panel split */
static int msg_w, msg_used;     /* msg_used: drawn since the last present */
static int msg_age = 99;          /* presents since the last draw */
static uint32_t drag_obj;          /* the drag-select object, from its draw call */
static int box_on, box_age = 99, box_x0, box_y0, box_x1, box_y1, box_colour;

/* The mouse cursor. The game draws it straight into the physical screen
 * (0x92340, from the mouse handler on every move, saving what was under it at
 * the screen offset 0x9ce38; 0x9258c puts that back), so it scaled with the
 * map zoom and, at a canvas switch, its saved background went back at an
 * offset of the old width (a flash). In a level in modern mode the presenter
 * draws it as its own layer instead (lbScreenView.cursor) and 0x92340 does
 * nothing: with "nothing saved" (0x9ce2c = 0) 0x9258c has nothing to put
 * back either. */
#define CURSOR_SPRITE 0x9ca6c   /* TbSprite *: +4 width, +5 height */
#define CURSOR_PIXELS 0x9de5c   /* the cursor bitmap, width x height, 0xfe = transparent */
#define CURSOR_OFF_X  0x9de54   /* added to the pointer: minus the hotspot */
#define CURSOR_OFF_Y  0x9de58
#define CURSOR_SAVED  0x9ce2c   /* 1 = the background under the cursor is saved */
#define MOUSE_XY      0x9caa0   /* lbDisplay.MouseX / MouseY */
#define CURRENT_IFC   0x157e8   /* gw_currentIFC */
#define IFC_LEVEL     0x85e9a   /* the level interface */
#define DRAG_FLAGS    0x267     /* the drag object's state byte */
#define DRAG_CORNERS  0x25c     /* its corners: start x, y, current x, y (SWORD) */
#define LBD_GWIN_X    0x9ca80   /* lbDisplay.GraphicsWindowX, Y, Width, Height */
static void *orig_cursor_draw;
static float cursor_scale = 1.0f;

static int cursor_layer_on(void)
{
    return mode == MODE_MODERN && level_active;
}

/* 1 while the port draws the cursor (the game's cursor blit draws nothing) */
int zoom_cursor_layer(void);
int zoom_cursor_layer(void)
{
    return cursor_layer_on();
}

uint32_t zoom_cursor_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_cursor_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (cursor_layer_on()) {
        D32(CURSOR_SAVED) = 0;
        return 1;
    }
    return wc_call(orig_cursor_draw, a, d, b, c);
}

/* 0x916f0 LbMousePlace: the swap code draws the cursor into WScreen before
 * a frame is copied out (and LbMouseRemove 0x91824 takes it off again). It
 * also locks the pointer (0x9ee5c = 1: moves are kept pending until
 * LbMouseRemove applies them), which stays. */
static void *orig_mouse_place;
uint32_t zoom_mouse_place(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_mouse_place(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (cursor_layer_on()) {
        D32(0x9ee5c) = 1;
        D32(CURSOR_SAVED) = 0;
        return 1;
    }
    return wc_call(orig_mouse_place, a, d, b, c);
}

/* vga.c */
void vid_set_level_canvas(int w, int h);

static int width_for(int rows)
{
    int w = (int)lround(rows * aspect / 32.0) * 32;
    return w < 640 ? 640 : w;
}

static int rows_for(float z)
{
    return z < 1.0f ? (int)lround(BASE_ROWS / z) : BASE_ROWS;
}

/* the view's shape (the screen's), and the canvas for a view of `rows` */
static double view_aspect(void)
{
    return (double)width_for(BASE_ROWS) / BASE_ROWS;
}

static int canvas_w_for(int rows)
{
    int w = (int)ceil(rows * view_aspect() / 32.0) * 32;
    return (w < 640 ? 640 : w) + 2 * MARGIN_X;
}

static int canvas_h_for(int rows)
{
    return rows + 2 * MARGIN_Y;
}

/* GWPORT_MODE: 0 = classic. Otherwise the largest canvas, for the buffers. */
int zoom_config(int *max_w, int *max_h)
{
    const char *m = getenv("GWPORT_MODE");
    int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
    if (sw > 0 && sh > 0) aspect = (double)sw / sh;
    const char *a = getenv("GWPORT_ASPECT");   /* e.g. 16:10 */
    int an, ad;
    if (a && sscanf(a, "%d:%d", &an, &ad) == 2 && an > 0 && ad > 0) aspect = (double)an / ad;
    if (aspect < 4.0 / 3.0) aspect = 4.0 / 3.0;
    if (m && !_stricmp(m, "classicwide")) mode = MODE_CLASSICWIDE;
    else if (m && !_stricmp(m, "modern")) mode = MODE_MODERN;
    else return 0;
    int rows = mode == MODE_MODERN ? rows_for(steps[0]) : 480;
    *max_w = mode == MODE_MODERN ? canvas_w_for(rows) : width_for(rows);
    *max_h = mode == MODE_MODERN ? canvas_h_for(rows) : rows;
    if (*max_w > 3840) { *max_w = 3840; }
    gw_log("display mode %s, aspect %.3f, largest canvas %dx%d", m, aspect, *max_w, *max_h);
    return 1;
}

/* the crop for zoom z in a w x h canvas, its centre (ox, oy) from the
 * canvas centre */
static void rect_for(float z, int w, int h, double ox, double oy, double *x, double *y, double *rw, double *rh)
{
    double vh = BASE_ROWS / z, a = view_aspect();
    if (vh > h - 2 * MARGIN_Y) vh = h - 2 * MARGIN_Y;
    if (vh * a > w - 2 * MARGIN_X) vh = (w - 2 * MARGIN_X) / a;
    double vw = vh * a;
    ox = ox < -MARGIN_X ? -MARGIN_X : ox > MARGIN_X ? MARGIN_X : ox;
    oy = oy < -MARGIN_Y ? -MARGIN_Y : oy > MARGIN_Y ? MARGIN_Y : oy;
    *rw = vw;
    *rh = vh;
    *x = (w - vw) / 2 + ox;
    *y = (h - vh) / 2 + oy;
}

/* The level canvas for the current zoom target (vga.c, entering the level). */
void zoom_level_canvas(int *w, int *h)
{
    if (mode == MODE_MODERN) {
        int rows = rows_for(steps[target]);
        *w = canvas_w_for(rows);
        *h = canvas_h_for(rows);
    } else if (mode == MODE_CLASSICWIDE) {
        *w = width_for(480);
        *h = 480;
    }
}

/* vga.c: a level is entered fresh (new game, next level, a save loaded):
 * the zoom goes back to 1x */
void zoom_reset(void)
{
    target = STEP_1X;
}

/* vga.c: the level interface is (de)activated with this canvas size */
void zoom_level_set(int active, int w, int h)
{
    if (active && !level_active) { shape_le = -1; rad_valid = 0; }   /* a new level: learn the panel again */
    level_active = active;
    canvas_w = w;
    canvas_h = h;
    pending_rows = shrink_rows = 0;
    if (active && mode == MODE_MODERN) {
        off_x = off_y = 0;
        rect_for(steps[target], w, h, 0, 0, &cx, &cy, &cw, &ch);
        tx = cx; ty = cy; tw = cw; th = ch;
    }
    if (!active || mode != MODE_MODERN) {   /* the effects hook (fx.c) stays */
        void (*fx)(uint32_t *, int, const unsigned char *, int, int, const uint32_t *) = lbScreenView.effects;
        memset(&lbScreenView, 0, sizeof lbScreenView);
        lbScreenView.effects = fx;
    }
}

/* Camera move (whole tiles) that keeps the centre when the canvas changes
 * from w0 x h0 to w1 x h1, and the pixel shift it makes (content of the old
 * canvas at q is at q - p in the new one). win.x + 1 moves the view by
 * (+32, +16), win.y + 1 by (-32, +16) (ScrollHandler's tables). */
static void camera_move(double dx, double dy, int *wx, int *wy, int *px, int *py)
{
    int a = (int)lround(dx / 32), b = (int)lround(dy / 16);
    if ((a + b) & 1) {   /* a = wx - wy and b = wx + wy have the same parity */
        int best_a = a + 1, best_b = b;
        double best = fabs(32.0 * (a + 1) - dx) + 2 * fabs(16.0 * b - dy), e;
        if ((e = fabs(32.0 * (a - 1) - dx) + 2 * fabs(16.0 * b - dy)) < best) { best = e; best_a = a - 1; best_b = b; }
        if ((e = fabs(32.0 * a - dx) + 2 * fabs(16.0 * (b + 1) - dy)) < best) { best = e; best_a = a; best_b = b + 1; }
        if ((e = fabs(32.0 * a - dx) + 2 * fabs(16.0 * (b - 1) - dy)) < best) { best = e; best_a = a; best_b = b - 1; }
        a = best_a;
        b = best_b;
    }
    *wx = (a + b) / 2;
    *wy = (b - a) / 2;
    *px = 32 * a;
    *py = 16 * b;
}

/* the switch to a w1 x h1 canvas: the camera move (whole tiles), the pixel
 * shift it makes, and the crop's new offset from the canvas centre. The
 * content at the crop's centre moves by -(w1 - w0) / 2 + off relative to the
 * new canvas centre; the tiles take the nearest whole step of that and the
 * crop the rest, rounded to whole output pixels at the zoom being reached
 * (no picture between pixels) */
static void switch_move(int w1, int h1, int *wx, int *wy, int *px, int *py, double *ox, double *oy)
{
    double dx = -(w1 - canvas_w) / 2.0 + off_x, dy = -(h1 - canvas_h) / 2.0 + off_y;
    camera_move(dx, dy, wx, wy, px, py);
    double rx = dx - *px, ry = dy - *py;
    double vh = BASE_ROWS / steps[target];
    if (vh > h1 - 2 * MARGIN_Y) vh = h1 - 2 * MARGIN_Y;
    double k = lbScreenAreaH > 0 ? lbScreenAreaH / vh : 0;   /* output px per canvas px */
    if (k > 0) {
        rx = round(rx * k) / k;
        ry = round(ry * k) / k;
    }
    *ox = rx < -MARGIN_X ? -MARGIN_X : rx > MARGIN_X ? MARGIN_X : rx;
    *oy = ry < -MARGIN_Y ? -MARGIN_Y : ry > MARGIN_Y ? MARGIN_Y : ry;
}

static void plan(void)
{
    int need = rows_for(steps[target]), nh = canvas_h_for(need);
    shrink_rows = 0;
    pending_rows = 0;
    if (nh > canvas_h) {
        pending_rows = need;          /* grow after the next present */
        return;
    }
    if (nh < canvas_h) {
        int w1 = canvas_w_for(need), wx, wy, px, py;
        double ox, oy;
        switch_move(w1, nh, &wx, &wy, &px, &py, &ox, &oy);
        rect_for(steps[target], w1, nh, ox, oy, &tx, &ty, &tw, &th);
        tx += px;                     /* in the current canvas */
        ty += py;
        shrink_rows = need;
        return;
    }
    rect_for(steps[target], canvas_w, canvas_h, off_x, off_y, &tx, &ty, &tw, &th);
}

/* The mouse wheel over the side panel scrolls the specialist's list (the
 * engineer's buildings, the botanist's plants, ...: four rows a page)
 * instead of zooming (GOALS "GUI"). The panel's list object is the panel
 * + 0x6b; the panel draw calls its draw (0x10210) at 0x13059, and only a
 * shown list gets to 0x107b0, whose first call (0x107c1) sets the graphics
 * window (0x86338(55, 165, 300, 300)); obj[4] is the list's mode (0, 1, 2:
 * drawn at 0x10265, 0x10471, 0x1070b). Its arrows (gadgets 0x13 / 0x14,
 * handler 0xfee9..) step the mode's top row at (obj + obj[4])[6], up while
 * it is above 0, down while top + 4 < the count at obj[0x4c]; the wheel
 * does the same. */
#define MENU_DRAW_CALL 0x13059
#define MENU_CLIP_CALL 0x107c1
static uint32_t menu_obj, menu_obj_draw;
static unsigned long menu_frame;   /* lbFrameCount when a list was last shown */

uint32_t zoom_menu_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_menu_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    menu_obj_draw = a;
    return GAME_CALL(0x10210, a, d, b, c);
}
uint32_t zoom_menu_clip(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_menu_clip(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    menu_obj = menu_obj_draw;
    menu_frame = lbFrameCount;
    return GAME_CALL(0x86338, a, d, b, c);
}

/* 1 = the pointer is on the side panel (the wheel is the panel's) */
static int panel_wheel(float dy)
{
    if (D32(CURRENT_IFC) != g_data_base + IFC_LEVEL) return 0;
    int mx = (int)D32(LBD_MMOUSE_X), my = (int)D32(LBD_MMOUSE_Y);
    int le = (int16_t)D16(MAP_DISPLAY + MD_LEFT_EDGE);
    int on = mx >= 0 && my >= 0 && my < GUI_H && (mx < le ||
             (lbScreenView.gui_w > 0 && mx < GUI_W && mask[my * GUI_W + mx]));
    if (!on) return 0;
    if (menu_obj && lbFrameCount - menu_frame <= 2) {
        uint8_t *o = (uint8_t *)(uintptr_t)menu_obj;
        uint8_t *top = o + (int8_t)o[4] + 6;
        int count = o[0x4c];
        if (dy > 0 && *top > 0) (*top)--;
        else if (dy < 0 && *top + 4 < count) (*top)++;
    }
    return 1;
}

static void wheel(float dy)
{
    if (panel_wheel(dy)) return;
    if (mode != MODE_MODERN || !level_active) return;
    int t = target + (dy > 0 ? 1 : -1);
    if (t < 0 || t >= NSTEPS) return;
    target = t;
    plan();
    /* A drag-select goes on through the zoom: its corners are canvas pixels,
     * which a crop step does not move, and a canvas switch moves them with
     * the content (zoom_after_present). */
}

/* In-between pictures (lbScreenTween, always on; GWPORT_PRESENT_FPS=0 off): while a frame waits for its
 * time (the game makes 30 to 60 a second), in-between pictures move the map
 * from the frame shown to the waiting one, as GWRecomp's camera
 * interpolation. The map moves by whole scroll steps (ScrollHandler); the
 * view's scroll in the b_screen torus (map_fx_scroll_x/y, ER MapDisplay)
 * gives the move d exactly, so nothing has to be measured from the pixels.
 * At a fraction a of the way the waiting frame is shown moved back by
 * (1 - a) d, and the gap it leaves is filled from the frame shown, moved by
 * a d. The panel (the GUI layer's pixels) stays. Things that move on their
 * own (units) are not interpolated: they step with the frames, as before.
 * Only in a modern-mode level; nothing of the game's memory is changed. */
extern int32_t map_fx_scroll_x, map_fx_scroll_y, map_fx_left;
extern uint32_t map_fx_frame;
extern int fx_shift_x, fx_shift_y;   /* fx.c: the picture is moved by this */
/* Gliding (GOALS "Smooth scrolling"): the picture's view position moves
 * along the path of the last frames' positions at their average speed (see
 * glide_step), so a scroll that moves the map on two turns of three
 * (medium) or every other turn (slow) glides evenly, and starts and stops
 * with an ease. The last HIST frames that moved the map are kept (hist,
 * oldest first; a frame that did not move replaces the newest picture) with
 * their positions g (canvas pixels, adding up the scroll changes) and the
 * path length c up to them; the frame waiting in the physical screen is the
 * path's end during in-between pictures. A picture at a path position is
 * made from the two frames on either side of it (compose). Real frames go
 * through it too (glide_frame: shown at the glide's position, the frame put
 * back after the present), so it also evens the steps at 60 pictures a
 * second. GWPORT_GLIDE=0: the plain in-between pictures (at the fraction a
 * between the last two frames). Presentation only. */
#define HIST 8
#define GLIDE_LAG 0.05    /* s */
#define GLIDE_EASE 0.08   /* s: the speed follows ScrollHandler's this fast */
extern float map_scroll_zoom, map_scroll_rate;   /* ER mapdisp.cpp */
extern int32_t map_radar_dx, map_radar_dy;        /* ER mapdisp.cpp */
static void radar_follow(int now);
static void radar_take(void);
typedef struct {
    uint8_t *img;
    uint8_t snap[GUI_W * GUI_H];
    double gx, gy, c;          /* position and path length */
    int32_t sx, sy;            /* the view's scroll in the b_screen torus */
    uint32_t frame;
} TwFrame;
static TwFrame hist[HIST];
static int hist_n;             /* valid entries: hist[HIST - hist_n .. HIST - 1] */
static uint8_t *tw_buf;
static size_t tw_size;
static int tw_w, tw_h, tw_left;
static unsigned long tw_count;
static int glide_on = 1;
static uint8_t *glided;        /* the physical screen, showing a glide picture */
static double gl_s;            /* the shown path position */
static uint64_t gl_t;          /* time of the last picture (ns) */
static double arc_c[8];        /* path length and time of the last 8 frames */
static uint64_t arc_t[8];
static int arc_n;

static TwFrame *newest(void) { return hist_n ? &hist[HIST - 1] : NULL; }

/* the move from the frame at (sx, sy) to the scroll now, the scroll
 * wrapping round the torus (w - left wide, h high); 0 = a jump */
static int scroll_delta(int32_t sx, int32_t sy, int32_t nx, int32_t ny, int w, int h, int left, int *dx, int *dy)
{
    int rw = w - left;
    int x = nx - sx, y = ny - sy;
    if (rw > 0) { if (x > rw / 2) x -= rw; else if (x < -rw / 2) x += rw; }
    if (y > h / 2) y -= h; else if (y < -h / 2) y += h;
    *dx = x;
    *dy = y;
    return abs(x) <= w / 4 && abs(y) <= h / 4;
}

/* a real frame (ps) goes into the history */
static void tween_record(const uint8_t *ps, int w, int h)
{
    if (!level_active || mode != MODE_MODERN || D32(CURRENT_IFC) != g_data_base + IFC_LEVEL || !ps) {
        hist_n = 0;
        return;
    }
    size_t n = (size_t)w * h;
    if (n > tw_size) {
        free(tw_buf);
        for (int i = 0; i < HIST; i++) free(hist[i].img);
        tw_buf = malloc(n);
        int ok = tw_buf != NULL;
        for (int i = 0; i < HIST; i++) ok &= (hist[i].img = malloc(n)) != NULL;
        tw_size = ok ? n : 0;
        hist_n = 0;
        if (!ok) return;
    }
    TwFrame *nw = newest();
    int dx = 0, dy = 0;
    int cont = nw && w == tw_w && h == tw_h && map_fx_left == tw_left &&
               scroll_delta(nw->sx, nw->sy, map_fx_scroll_x, map_fx_scroll_y, w, h, tw_left, &dx, &dy);
    if (cont && (nw->frame == map_fx_frame || (!dx && !dy))) {
        /* no new game frame, or one that did not move: the newest picture
         * only (a still map keeps the path it came along, for the ease) */
        memcpy(nw->img, ps, n);
        memcpy(nw->snap, snap, sizeof nw->snap);
        if (nw->frame != map_fx_frame) {
            nw->frame = map_fx_frame;
            memmove(arc_c, arc_c + 1, sizeof arc_c - sizeof arc_c[0]);
            memmove(arc_t, arc_t + 1, sizeof arc_t - sizeof arc_t[0]);
            arc_c[7] = nw->c;
            arc_t[7] = SDL_GetTicksNS();
            if (arc_n < 8) arc_n++;
        }
        return;
    }
    double gx = 0, gy = 0, c = 0;
    if (cont) {
        gx = nw->gx + dx;
        gy = nw->gy + dy;
        c = nw->c + sqrt((double)dx * dx + (double)dy * dy);
        /* the oldest out */
        uint8_t *spare = hist[0].img;
        memmove(&hist[0], &hist[1], sizeof hist[0] * (HIST - 1));
        hist[HIST - 1].img = spare;
        if (hist_n < HIST) hist_n++;
    } else {
        hist_n = 1;
        gl_s = 0;
        arc_n = 0;
    }
    TwFrame *f = &hist[HIST - 1];
    memcpy(f->img, ps, n);
    memcpy(f->snap, snap, sizeof f->snap);
    f->gx = gx; f->gy = gy; f->c = c;
    f->sx = map_fx_scroll_x; f->sy = map_fx_scroll_y;
    f->frame = map_fx_frame;
    tw_w = w; tw_h = h; tw_left = map_fx_left;
    memmove(arc_c, arc_c + 1, sizeof arc_c - sizeof arc_c[0]);
    memmove(arc_t, arc_t + 1, sizeof arc_t - sizeof arc_t[0]);
    arc_c[7] = c;
    arc_t[7] = SDL_GetTicksNS();
    if (arc_n < 8) arc_n++;
}

/* dst row = src row moved by s (dst[x] = src[x - s]), the rest untouched */
static void tween_row(uint8_t *dst, const uint8_t *src, int s, int w)
{
    int x0 = s > 0 ? s : 0, x1 = s < 0 ? w + s : w;
    if (x1 > x0) memcpy(dst + x0, src + x0 - s, (size_t)(x1 - x0));
}

/* The minimap (IsoMapBuffer's PixBuffer at MapDisplay+0x28: x, y, w, h
 * words) sticks out past leftEdge over the map. Its whole box is panel: a
 * minimap pixel the same colour as the map under it would otherwise count
 * as map and show the map layer there (land in the minimap's sea). */
static int rad_x0, rad_y0, rad_x1, rad_y1;
static void radar_box(void)
{
    const uint8_t *pb = (const uint8_t *)(uintptr_t)D32(MAP_DISPLAY + 0x28);
    rad_x0 = rad_y0 = rad_x1 = rad_y1 = 0;
    if (!pb) return;
    int16_t x = *(const int16_t *)pb, y = *(const int16_t *)(pb + 2);
    int16_t w = *(const int16_t *)(pb + 4), h = *(const int16_t *)(pb + 6);
    if (w <= 0 || h <= 0 || w > GUI_W || h > GUI_H) return;
    rad_x0 = x; rad_y0 = y; rad_x1 = x + w; rad_y1 = y + h;
}
#define IN_RADAR(x, y) ((x) >= rad_x0 && (x) < rad_x1 && (y) >= rad_y0 && (y) < rad_y1)

/* (x, y) of a frame is the panel (or a GUI pixel over the map, as the GUI
 * layer's mask): sn is the frame's map snapshot */
static int tween_gui(const uint8_t *img, const uint8_t *sn, int w, int le, int x, int y)
{
    return y >= 0 && y < GUI_H && x >= 0 && x < GUI_W && (x < le || IN_RADAR(x, y) || img[y * w + x] != sn[y * GUI_W + x]);
}

/* the picture at view position (vx, vy) into tw_buf, from frame A (older)
 * and frame B (newer, at gb): B moved by sx = gb - v, the gap it leaves
 * from A moved by px = ga - v. The panel stays (from `top`, the frame whose
 * panel is shown: the newest). */
static void compose(const uint8_t *A, const uint8_t *Asnap, double ax, double ay,
                    const uint8_t *B, const uint8_t *Bsnap, double bx, double by,
                    double vx, double vy, const uint8_t *top, const uint8_t *topsnap, int w, int h)
{
    int sx = (int)lround(bx - vx), sy = (int)lround(by - vy);
    int px = (int)lround(ax - vx), py = (int)lround(ay - vy);
    int le = (int16_t)D16(MAP_DISPLAY + MD_LEFT_EDGE);
    radar_box();
    for (int y = 0; y < h; y++) {
        uint8_t *d = tw_buf + (size_t)y * w;
        int qy = y - py, cy0 = y - sy;
        if (qy >= 0 && qy < h) tween_row(d, A + (size_t)qy * w, px, w);
        else memset(d, 0, (size_t)w);
        if (cy0 >= 0 && cy0 < h) tween_row(d, B + (size_t)cy0 * w, sx, w);
        /* the panel is not map: where B's part comes from its panel, A has
         * the map (it went under the panel) */
        if (cy0 < 0 || cy0 >= GUI_H) continue;
        int x0 = sx > 0 ? sx : 0, x1 = GUI_W + sx < w ? GUI_W + sx : w;
        for (int x = x0; x < x1; x++) {
            if (!tween_gui(B, Bsnap, w, le, x - sx, cy0)) continue;
            int xp = x - px;
            if (xp >= 0 && xp < w && qy >= 0 && qy < h && !tween_gui(A, Asnap, w, le, xp, qy))
                d[x] = A[(size_t)qy * w + xp];
        }
    }
    /* the panel stays: the GUI layer's pixels, as zoom_before_present's mask */
    for (int y = 0; y < GUI_H && y < h; y++) {
        const uint8_t *p = top + (size_t)y * w, *s2 = topsnap + y * GUI_W;
        uint8_t *d = tw_buf + (size_t)y * w;
        for (int x = 0; x < GUI_W && x < w; x++)
            if (x < le || IN_RADAR(x, y) || p[x] != s2[x]) d[x] = p[x];
    }
}

/* The path's points: the history, then (pending) the frame waiting in the
 * physical screen. Fills pts and returns their count. */
typedef struct { const uint8_t *img, *snap; double x, y, c; } PathPt;
static int path_points(PathPt *pts, const uint8_t *pending, int w, int h)
{
    int n = 0;
    for (int i = HIST - hist_n; i < HIST; i++)
        pts[n++] = (PathPt){ hist[i].img, hist[i].snap, hist[i].gx, hist[i].gy, hist[i].c };
    TwFrame *nw = newest();
    int dx, dy;
    if (pending && nw && map_fx_frame != nw->frame &&
        scroll_delta(nw->sx, nw->sy, map_fx_scroll_x, map_fx_scroll_y, w, h, tw_left, &dx, &dy))
        pts[n++] = (PathPt){ pending, snap, nw->gx + dx, nw->gy + dy,
                             nw->c + sqrt((double)dx * dx + (double)dy * dy) };
    return n;
}

/* Moves the shown path position for a picture now. a: the fraction of the
 * way from the newest kept frame to the end (the plain in-between
 * position, which the glide is drawn towards). */
static void glide_step(const PathPt *pts, int n, double a)
{
    double lo = pts[0].c, end = pts[n - 1].c;
    double want = n >= 2 && pts[n - 1].img != hist[HIST - 1].img
                ? pts[n - 2].c + a * (end - pts[n - 2].c) : end;
    /* the time the picture will be shown: with vsync the refresh after the
     * last present returned (the pictures are made at the game's times and
     * right after presents, which are not when they are seen) */
    uint64_t now = SDL_GetTicksNS();
    if (lbScreenVSync && lbScreenPresentDone && now >= lbScreenPresentDone) {
        uint64_t rf = lbScreenRefreshNs(), k = (now - lbScreenPresentDone + rf - 1) / rf;
        now = lbScreenPresentDone + (k ? k : 1) * rf;
    }
    if (now < gl_t) now = gl_t;
    double dt = gl_t ? (now - gl_t) / 1e9 : 0;
    gl_t = now;
    if (dt > 0.1) dt = 0.1;
    if (!glide_on) {
        gl_s = want;
        return;
    }
    /* The speed is the one ScrollHandler steps at (map_scroll_rate, canvas
     * pixels per turn, times the turns a second), eased over GLIDE_EASE: it
     * knows the rate, which a pattern of steps (0.44 a turn repeats every 9
     * turns) only shows over many frames. The place is the mean point of
     * the last 6 frames moved on at that speed. The shown position goes at
     * the speed, GLIDE_LAG behind that place, so there is always path ahead
     * (it never waits for a frame); a pull keeps it there. */
    static double v_s;
    double v_cmd = (double)map_scroll_rate * (lbFrameRateLimit ? lbFrameRateLimit : 60);
    v_s += (v_cmd - v_s) * (dt / GLIDE_EASE < 1 ? dt / GLIDE_EASE : 1);
    double v = v_s, target = end;
    if (arc_n >= 2) {
        int k = arc_n < 7 ? arc_n : 7;
        int m = k < 6 ? k : 6;
        double tm = 0, cm = 0;
        for (int q = 8 - m; q < 8; q++) { tm += (double)(int64_t)(arc_t[q] - arc_t[7]) / 1e9; cm += arc_c[q]; }
        tm /= m; cm /= m;
        target = cm + v * ((double)(int64_t)(now - arc_t[7]) / 1e9 - tm - GLIDE_LAG);
        if (target > end) target = end;
    }
    gl_s += v * dt;
    /* gentle while it moves (the target goes on in steps), firm when it
     * stops, so the ease out ends in about 0.3 s */
    double gain = 3 + 15 * exp(-v / 150);
    gl_s += (target - gl_s) * (dt * gain < 1 ? dt * gain : 1);
    if (gl_s < lo) gl_s = lo;
    if (gl_s > end) gl_s = end;
}

/* the picture at the shown path position into tw_buf; 0 = the newest
 * point as it is (nothing to move). Sets fx_shift. */
static int glide_picture(const PathPt *pts, int n, int w, int h)
{
    const PathPt *e = &pts[n - 1];
    if (fabs(gl_s - e->c) < 0.25) return 0;
    int i = 0;
    while (i < n - 2 && pts[i + 1].c < gl_s) i++;
    const PathPt *A = &pts[i], *B = &pts[i + 1];
    double seg = B->c - A->c, f = seg > 0 ? (gl_s - A->c) / seg : 1;
    double vx = A->x + f * (B->x - A->x), vy = A->y + f * (B->y - A->y);
    compose(A->img, A->snap, A->x, A->y, B->img, B->snap, B->x, B->y, vx, vy, e->img, e->snap, w, h);
    fx_shift_x = (int)lround(e->x - vx);
    fx_shift_y = (int)lround(e->y - vy);
    return 1;
}

static void zoom_tween(double a)
{
    if (!hist_n || !level_active || mode != MODE_MODERN || D32(CURRENT_IFC) != g_data_base + IFC_LEVEL ||
        map_fx_left != tw_left)
        return;
    int w = (int)D32(LBD_PHYS_W), h = (int)D32(LBD_PHYS_H);
    const uint8_t *cur = (const uint8_t *)(uintptr_t)D32(LBD_PHYS_SCREEN);
    if (!cur || w != tw_w || h != tw_h || w != canvas_w || h != canvas_h || w < GUI_W || h < GUI_H) return;
    PathPt pts[HIST + 1];
    int n = path_points(pts, cur, w, h);
    if (a < 0) a = 0;
    if (a > 1) a = 1;
    glide_step(pts, n, a);
    in_tween = 1;
    if (glide_picture(pts, n, w, h)) LbScreenPresentTween(tw_buf);
    else LbScreenPresentTween(pts[n - 1].img == cur ? cur : pts[n - 1].img);
    in_tween = 0;
    fx_shift_x = fx_shift_y = 0;
    tw_count++;
}

/* a real frame (zoom_before_present, after the panel split): into the
 * history, and shown at the glide's position */
static void glide_frame(uint8_t *ps, int w, int h)
{
    tween_record(ps, w, h);
    if (!hist_n || w < GUI_W || h < GUI_H) return;
    PathPt pts[HIST + 1];
    int n = path_points(pts, NULL, w, h);
    glide_step(pts, n, 1);
    /* the game goes on from the physical screen's pixels: the frame is put
     * back after it has been shown (zoom_after_present) */
    if (glide_picture(pts, n, w, h) && (uintptr_t)ps != (uintptr_t)D32(LBD_WSCREEN)) {
        memcpy(ps, tw_buf, (size_t)w * h);
        glided = ps;
    } else
        fx_shift_x = fx_shift_y = 0;
}

/* lbScreenAfterPresent: a pending canvas switch, between two frames. The
 * things' screen positions (MapDisplay::PutThingInBucket, called from the
 * game logic of the 18 thing types) are taken before the map is drawn, so a
 * switch at the map draw showed one frame of sprites placed for the old
 * camera: the sprites jumped. At the frame boundary the next frame's logic
 * and drawing both see the new camera; vid_set_level_canvas makes the next
 * map draw a full redraw. */
static void zoom_after_present(void)
{
    fx_shift_x = fx_shift_y = 0;
    if (glided) {
        if (hist_n && (uintptr_t)glided == (uintptr_t)D32(LBD_PHYS_SCREEN))
            memcpy(glided, hist[HIST - 1].img, (size_t)tw_w * tw_h);
        glided = NULL;
    }
    msg_age = msg_used ? 0 : msg_age + 1;
    msg_used = 0;
    box_age = box_on ? 0 : box_age + 1;
    box_on = 0;
    if (!pending_rows || !level_active || mode != MODE_MODERN) return;
    int h1 = canvas_h_for(pending_rows), w1 = canvas_w_for(pending_rows), wx, wy, px, py;
    pending_rows = 0;
    double nox, noy;
    switch_move(w1, h1, &wx, &wy, &px, &py, &nox, &noy);
    void *md = (void *)(uintptr_t)(g_data_base + MAP_DISPLAY);
    int16_t *win = (int16_t *)md;
    win[0] = (int16_t)((win[0] + wx + 128) & 127);
    win[1] = (int16_t)((win[1] + wy + 128) & 127);
    D32(ENGINE_BASE_X) = (uint32_t)(int32_t)win[0];
    D32(ENGINE_BASE_Y) = (uint32_t)(int32_t)win[1];
    uint8_t *iso = (uint8_t *)md + 39;   /* isoMap.topX / topY, as ScrollHandler */
    iso[9] = (uint8_t)((uint8_t)win[0] - 0x26) & 0x7f;
    iso[10] = (uint8_t)((uint8_t)win[1] - 0x30) & 0x7f;
    gw_log("zoom: canvas %dx%d -> %dx%d, win += (%d, %d) = (%d, %d), shift (%d, %d), offset (%.2f, %.2f) -> (%.2f, %.2f), crop %.1f,%.1f %.1fx%.1f",
           canvas_w, canvas_h, w1, h1, wx, wy, win[0], win[1], px, py, off_x, off_y, nox, noy, cx, cy, cw, ch);
    /* the game's pointer, unless it is on the GUI layer (the panel does not
     * move), goes with the content: until the next present maps the real
     * pointer through the new layout, it would point at another spot of the
     * map for a frame (on an edge: a one-tile edge scroll) */
    int mx = (int)D32(LBD_MMOUSE_X), my = (int)D32(LBD_MMOUSE_Y);
    int on_gui = lbScreenView.gui_w > 0 && mx >= 0 && my >= 0 && mx < GUI_W && my < GUI_H && mask[my * GUI_W + mx];
    vid_set_level_canvas(w1, h1);
    if (!on_gui) {
        mx -= px;
        my -= py;
        mx = mx < 0 ? 0 : mx >= w1 ? w1 - 1 : mx;
        my = my < 0 ? 0 : my >= h1 ? h1 - 1 : my;
        D32(LBD_MMOUSE_X) = D32(MOUSE_XY) = (uint32_t)mx;
        D32(LBD_MMOUSE_Y) = D32(MOUSE_XY + 4) = (uint32_t)my;
    }
    /* a drag-select box keeps covering the same part of the map: the drag
     * object (zoom_drag_draw) holds the start corner at +0x25c/+0x25e (the
     * pointer when pressed, 0x1df05) and the current one at +0x260/+0x262
     * (set from the pointer on its moves, 0x1dec5), screen SWORDs; its state
     * at +0x267: bit 1 pressed, bit 0 box active (released: 0xe1e0 selects) */
    if (drag_obj && D32(CURRENT_IFC) == g_data_base + IFC_LEVEL &&
        (*(uint8_t *)(uintptr_t)(drag_obj + DRAG_FLAGS) & 3)) {
        int16_t *corner = (int16_t *)(uintptr_t)(drag_obj + DRAG_CORNERS);
        for (int i = 0; i < 4; i += 2) {
            corner[i] = (int16_t)(corner[i] - px);
            corner[i + 1] = (int16_t)(corner[i + 1] - py);
        }
        gw_log("zoom: drag-select corners moved by (%d, %d)", -px, -py);
    }
    /* the crop now in the new canvas: old q is at q - p */
    cx -= px;
    cy -= py;
    canvas_w = w1;
    canvas_h = h1;
    off_x = nox;
    off_y = noy;
    plan();
    radar_follow(1);   /* the switch put the minimap's corner at v1.1's place */
}

/* er_MapDraw, after the map: the snapshot for the GUI layer's mask */
void zoom_after_map(void)
{
    if (!level_active || mode != MODE_MODERN) return;
    const uint8_t *ws = (const uint8_t *)(uintptr_t)D32(LBD_WSCREEN);
    int w = (int)D32(LBD_GFX_W), h = (int)D32(LBD_GFX_H);
    if (!ws || w < GUI_W || h < GUI_H) return;
    for (int y = 0; y < GUI_H; y++)
        memcpy(snap + y * GUI_W, ws + y * w, GUI_W);
    snap_fresh = 1;
}

/* For the debug overlay (hotkeys.c): the zoom shown now (rows of the
 * 540-row base scale on screen), the step it is heading to and the canvas.
 * 0 outside a modern-mode level. */
int zoom_info(char *buf, int n);
int zoom_info(char *buf, int n)
{
    if (!level_active || mode != MODE_MODERN || ch <= 0) return 0;
    snprintf(buf, (size_t)n, "zoom %.2fx -> %.2fx  canvas %dx%d", BASE_ROWS / ch, steps[target], canvas_w, canvas_h);
    return 1;
}

/* region from the learnt shape: 1 the panel or a hole in it, 0 the map */
static void shape_mask(int le)
{
    static int16_t stack[GUI_W * GUI_H][2];
    for (int y = 0; y < GUI_H; y++)
        for (int x = 0; x < GUI_W; x++)
            region[y * GUI_W + x] = x < le || IN_RADAR(x, y) || shape[y * GUI_W + x] ? 1 : 2;   /* 2: not reached yet */
    /* the map: what the strip's open edges (top, right, bottom) reach */
    int n = 0;
    for (int x = le; x < GUI_W; x++) {
        if (region[x] == 2) { region[x] = 0; stack[n][0] = (int16_t)x; stack[n][1] = 0; n++; }
        int b = (GUI_H - 1) * GUI_W + x;
        if (region[b] == 2) { region[b] = 0; stack[n][0] = (int16_t)x; stack[n][1] = GUI_H - 1; n++; }
    }
    for (int y = 0; y < GUI_H; y++) {
        int r = y * GUI_W + GUI_W - 1;
        if (region[r] == 2) { region[r] = 0; stack[n][0] = GUI_W - 1; stack[n][1] = (int16_t)y; n++; }
    }
    while (n > 0) {
        n--;
        int x = stack[n][0], y = stack[n][1];
        static const int d[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
        for (int k = 0; k < 4; k++) {
            int nx = x + d[k][0], ny = y + d[k][1];
            if (nx < le || nx >= GUI_W || ny < 0 || ny >= GUI_H) continue;
            uint8_t *q = &region[ny * GUI_W + nx];
            if (*q == 2) { *q = 0; stack[n][0] = (int16_t)nx; stack[n][1] = (int16_t)ny; n++; }
        }
    }
    for (int i = 0; i < GUI_W * GUI_H; i++)
        if (region[i]) region[i] = 1;
}

/* a real frame (ps, pitch w): learn the shape, keep the GUI layer's
 * pixels, put the map back where the panel sticks out */
static void panel_split(uint8_t *ps, int w)
{
    int le = (int16_t)D16(MAP_DISPLAY + MD_LEFT_EDGE);
    if (le < 0 || le > GUI_W) le = GUI_W;
    radar_box();
    if (le != shape_le) {
        memset(shape, 0, sizeof shape);
        memset(shape_n, 0, sizeof shape_n);
        shape_warm = 0;
        shape_le = le;
        shape_dirty = 1;
    }
    /* a frame without the panel drawn past leftEdge (the first after a
     * canvas switch): the last frame's GUI layer stays */
    int drawn = 0, known = 0;
    for (int y = 0; y < GUI_H; y++) {
        const uint8_t *p = ps + (size_t)y * w, *sn = snap + y * GUI_W, *sh = shape + y * GUI_W;
        for (int x = le; x < GUI_W; x++)
            if (sh[x]) { known++; drawn += p[x] != sn[x]; }
    }
    if (known > 64 && drawn == 0) return;
    /* the shape is learnt only from a frame whose map was just snapshot: an
     * older frame (the first of a level, or a glided picture) differs from
     * the snapshot all over the map, and what it taught stayed as panel
     * (black where the map came back). Nor from a frame that would add over
     * half the strip at once. */
    int learn = snap_fresh;
    snap_fresh = 0;
    if (learn && shape_warm < SHAPE_WARM) shape_warm++;
    int warm = shape_warm < SHAPE_WARM;
    if (learn) {
        int add = 0;
        for (int y = 0; y < GUI_H; y++) {
            const uint8_t *p = ps + (size_t)y * w, *sn = snap + y * GUI_W, *sh = shape + y * GUI_W;
            for (int x = le; x < GUI_W; x++) add += !sh[x] && p[x] != sn[x];
        }
        if (add > (GUI_W - le) * GUI_H / 2) learn = 0;
    }
    for (int y = 0; y < GUI_H; y++) {
        const uint8_t *p = ps + (size_t)y * w, *sn = snap + y * GUI_W;
        uint8_t *sh = shape + y * GUI_W, *sc = shape_n + y * GUI_W;
        for (int x = le; learn && x < GUI_W; x++) {
            int diff = p[x] != sn[x];
            if (!sh[x]) {
                if (!diff) sc[x] = 0;
                else if (++sc[x] >= SHAPE_IN) { sh[x] = 1; sc[x] = 0; shape_dirty = 1; }
            } else if (diff)
                sc[x] = 0;
            else if (++sc[x] >= SHAPE_OUT) { sh[x] = 0; sc[x] = 0; shape_dirty = 1; }
        }
        memcpy(gui_px + y * GUI_W, p, GUI_W);
    }
    if (shape_dirty) {
        shape_mask(le);
        shape_dirty = 0;
    }
    /* this frame's mask: past leftEdge a panel pixel the same as the map
     * under it is where the game left the map showing (a hole, or text
     * gone from the info box): black */
    for (int y = 0; y < GUI_H; y++) {
        const uint8_t *p = ps + (size_t)y * w, *sn = snap + y * GUI_W, *r = region + y * GUI_W;
        uint8_t *m = mask + y * GUI_W;
        for (int x = 0; x < GUI_W; x++)
            m[x] = !r[x] ? (warm && x >= le && p[x] != sn[x]) : (x < le || IN_RADAR(x, y) || p[x] != sn[x]) ? 1 : 2;
    }
    radar_take();   /* the minimap's window: a layer of its own (mask 3) */
    /* the frame keeps the map where the panel sticks out (not the game's
     * WScreen: the physical screen is the port's copy of it) */
    if ((uintptr_t)ps == (uintptr_t)D32(LBD_WSCREEN)) return;
    for (int y = 0; y < GUI_H; y++) {
        uint8_t *p = ps + (size_t)y * w;
        const uint8_t *sn = snap + y * GUI_W, *m = mask + y * GUI_W;
        for (int x = le; x < GUI_W; x++)
            if (m[x]) p[x] = sn[x];
    }
}

/* Left of leftEdge the game draws no map: there the canvas holds the game's
 * panel (beside the GUI layer's panel) and, below it, whatever was drawn
 * there last (the end-of-level screen's panel). At rest the GUI layer or the
 * crop hides it, but while the crop animates (1x to 1.5x) the map layer shows
 * it enlarged below the panel: a ghost. It gets the map beside it, mirrored.
 * Not in the game's WScreen (the physical screen is the port's copy). */
static void strip_fill(uint8_t *ps, int w, int h)
{
    int le = (int16_t)D16(MAP_DISPLAY + MD_LEFT_EDGE);
    if (le <= 0 || 2 * le > w || (uintptr_t)ps == (uintptr_t)D32(LBD_WSCREEN)) return;
    for (int y = 0; y < h; y++) {
        uint8_t *p = ps + (size_t)y * w;
        for (int x = 0; x < le; x++) p[x] = p[2 * le - 1 - x];
    }
}

/* The minimap shows the map round its top corner (IsoMapBuffer topX/topY,
 * MapDisplay +0x30/+0x31), which v1.1 puts at win - (0x26, 0x30): centred
 * for a 640 x 480 view only. Zooming moves win (the camera keeps the
 * centre), so the minimap moved. The corner also gets the whole tiles from
 * that view's centre (384, 240) to the centre of the map shown, so the
 * minimap stays where it is at any zoom (ScrollHandler adds them too). */
#define MD_TOP_X 0x30          /* MapDisplay isoMap (+0x27) topX, topY */
#define MD_SCROLL_COUNT 0x11d5
#define ISO_REDRAW 0x6cb80     /* IsoMapBuffer::ReDraw (eax = isoMap) */

/* tiles from the v1.1 view's centre to the centre of the map shown */
static void radar_centre(double *ox, double *oy)
{
    double wg = width_for(BASE_ROWS), pw = panel_fit ? 128.0 * BASE_ROWS / GUI_H : 128.0;
    double xc = cx + cw * (pw + wg) / (2 * wg), yc = cy + ch / 2;
    double dx = xc - 384, dy = yc - 240;
    *ox = (dx / 32 + dy / 16) / 2;
    *oy = (dy / 16 - dx / 32) / 2;
}

/* the corner follows the centre: on a change (or when other code put it
 * back at v1.1's place: the canvas switch, CenterOn) it is set and the
 * minimap redrawn (ReDraw, and the panel draws it again: scrollCount 2, as
 * after a scroll) */
static void radar_follow(int now)
{
    /* the minimap is there: its PixBuffer and the FlatMap's data */
    if (!D32(MAP_DISPLAY + 0x28) || !D32(MAP_DISPLAY + 0x21) || D32(CURRENT_IFC) != g_data_base + IFC_LEVEL) return;
    double ox, oy;
    radar_centre(&ox, &oy);
    int nx = (int)lround(ox), ny = (int)lround(oy);
    int wx = (int16_t)D16(MAP_DISPLAY), wy = (int16_t)D16(MAP_DISPLAY + 2);
    uint8_t tx = (uint8_t)((wx - 0x26 + nx) & 0x7f), ty = (uint8_t)((wy - 0x30 + ny) & 0x7f);
    if (!now && nx == map_radar_dx && ny == map_radar_dy &&
        D8(MAP_DISPLAY + MD_TOP_X) == tx && D8(MAP_DISPLAY + MD_TOP_X + 1) == ty) return;
    map_radar_dx = nx;
    map_radar_dy = ny;
    D8(MAP_DISPLAY + MD_TOP_X) = tx;
    D8(MAP_DISPLAY + MD_TOP_X + 1) = ty;
    GAME_CALL(ISO_REDRAW, g_data_base + MAP_DISPLAY + 0x27, 0, 0, 0);
    D8(MAP_DISPLAY + MD_SCROLL_COUNT) = 2;
}

/* The minimap (IsoMapBuffer, 88 x 89 at (50, 19)): it shows the map around
 * its top corner, which v1.1 put at win - (0x26, 0x30) for a 640 x 480 view.
 * 1. It stays on the map shown: whole tiles (map_radar_dx/dy, ER
 *    ScrollHandler) move the corner by how far the centre of the map shown
 *    (from the crop, beside the panel) is from that view's (384, 240).
 * 2. It moves smoothly: its pixels (ReDraw's hexagon, with the unit dots)
 *    are a layer of their own under the GUI layer (TbScreenView.radar, the
 *    GUI mask 3 there), moved by what is left: the part of a tile, and the
 *    glide's offset from the newest frame. RAD_M pixels round it repeat the
 *    nearest minimap pixel (under the panel's frame). */
#define RAD_W 88
#define RAD_H 89
#define RAD_M 10
#define RL_W (RAD_W + 2 * RAD_M)
#define RL_H (RAD_H + 2 * RAD_M)
static uint8_t rad_in[RAD_H * RAD_W];        /* written by ReDraw */
static uint8_t rad_vis[RAD_H * RAD_W];       /* in the round window (not under its frame) */
static int16_t rad_src[RL_W * RL_H];          /* the window pixel each layer pixel shows */
static uint8_t rad_near[RL_W * RL_H];         /* within RAD_M of the window */
static uint8_t rad_layer[RL_W * RL_H], rad_alpha[RL_W * RL_H];
static int rad_ready, rad_known, rad_valid, rad_top_x, rad_top_y;
#define RAD_S 7   /* the most the layer moves (pixels) */

static void rad_init(void)
{
    for (int mx = 0; mx < 100; mx++)
        for (int my = 0; my < 100; my++) {
            int d = mx - my;
            if (d > 50 || d < -50) continue;
            int px = d + 43, py = my + (d >> 1) - 6;
            if (px >= 0 && px < RAD_W && py >= 0 && py < RAD_H) rad_in[py * RAD_W + px] = 1;
        }
    rad_ready = 1;
}

/* The round window: ReDraw's pixels minus the frame drawn over their edge.
 * From outside ReDraw's hexagon a fill goes through the pixels that differ
 * from ReDraw's buffer: the frame (unit dots inside are not reached). Only
 * learnt from a frame that matches the buffer almost everywhere. */
static void rad_learn(const uint8_t *data)
{
    static uint8_t ring[RAD_H * RAD_W];
    static int16_t q[RAD_H * RAD_W];
    int ndiff = 0, n = 0;
    for (int i = 0; i < RAD_W * RAD_H; i++) {
        ring[i] = 0;
        if (rad_in[i] && gui_px[(rad_y0 + i / RAD_W) * GUI_W + rad_x0 + i % RAD_W] != data[i]) ndiff++;
    }
    if (ndiff > 1500) return;
    for (int i = 0; i < RAD_W * RAD_H; i++) {
        int x = i % RAD_W, y = i / RAD_W, edge = 0;
        if (!rad_in[i] || gui_px[(rad_y0 + y) * GUI_W + rad_x0 + x] == data[i]) continue;
        if (x == 0 || y == 0 || x == RAD_W - 1 || y == RAD_H - 1) edge = 1;
        else edge = !rad_in[i - 1] || !rad_in[i + 1] || !rad_in[i - RAD_W] || !rad_in[i + RAD_W];
        if (edge) { ring[i] = 1; q[n++] = (int16_t)i; }
    }
    for (int k = 0; k < n; k++) {
        int i = q[k], x = i % RAD_W, y = i / RAD_W;
        static const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
        for (int d = 0; d < 4; d++) {
            int xx = x + dx[d], yy = y + dy[d], j = yy * RAD_W + xx;
            if (xx < 0 || yy < 0 || xx >= RAD_W || yy >= RAD_H || ring[j] || !rad_in[j]) continue;
            if (gui_px[(rad_y0 + yy) * GUI_W + rad_x0 + xx] == data[j]) continue;
            ring[j] = 1;
            q[n++] = (int16_t)j;
        }
    }
    for (int i = 0; i < RAD_W * RAD_H; i++) rad_vis[i] = rad_in[i] && !ring[i];
    for (int ey = 0; ey < RL_H; ey++)
        for (int ex = 0; ex < RL_W; ex++) {
            int bx = ex - RAD_M, by = ey - RAD_M, best = 0, bd = 1 << 30;
            for (int i = 0; i < RAD_W * RAD_H; i++) {
                if (!rad_vis[i]) continue;
                int ddx = i % RAD_W - bx, ddy = i / RAD_W - by, dd = ddx * ddx + ddy * ddy;
                if (dd < bd) { bd = dd; best = i; if (!dd) break; }
            }
            rad_src[ey * RL_W + ex] = (int16_t)best;
            rad_near[ey * RL_W + ex] = bd <= RAD_M * RAD_M;
        }
    rad_known = 1;
    gw_log("minimap: round window learnt (%d frame pixels over the hexagon)", n);
}

/* a real frame's minimap pixels (from gui_px) into the layer, and the GUI
 * mask 3 over the window. Pixels round the window (the frame moves over
 * them) are drawn only where the GUI layer is opaque for RAD_S pixels all
 * round, so they never show past the panel. */
static void radar_take(void)
{
    rad_valid = 0;
    if (rad_x1 - rad_x0 != RAD_W || rad_y1 - rad_y0 != RAD_H || rad_x0 - RAD_M - RAD_S < 0 ||
        rad_y0 - RAD_M - RAD_S < 0 || rad_x1 + RAD_M + RAD_S > GUI_W || rad_y1 + RAD_M + RAD_S > GUI_H) return;
    if (!rad_ready) rad_init();
    if (!rad_known) {
        const uint8_t *pb = (const uint8_t *)(uintptr_t)D32(MAP_DISPLAY + 0x28);
        const uint8_t *data = pb ? (const uint8_t *)(uintptr_t)*(const uint32_t *)(pb + 0x28) : NULL;
        if (!data) return;
        rad_learn(data);
        if (!rad_known) return;
    }
    /* opaque for RAD_S all round: a row then column minimum of the mask */
    enum { OW = RL_W + 2 * RAD_S, OH = RL_H + 2 * RAD_S };
    static uint8_t op[OH * OW], orow[OH * OW];
    int ox0 = rad_x0 - RAD_M - RAD_S, oy0 = rad_y0 - RAD_M - RAD_S;
    for (int y = 0; y < OH; y++)
        for (int x = 0; x < OW; x++)
            op[y * OW + x] = mask[(oy0 + y) * GUI_W + ox0 + x] != 0;
    for (int y = 0; y < OH; y++)
        for (int x = RAD_S; x < OW - RAD_S; x++) {
            uint8_t a = 1;
            for (int k = -RAD_S; k <= RAD_S && a; k++) a = op[y * OW + x + k];
            orow[y * OW + x] = a;
        }
    for (int ey = 0; ey < RL_H; ey++)
        for (int ex = 0; ex < RL_W; ex++) {
            int e = ey * RL_W + ex, b = rad_src[e];
            rad_layer[e] = gui_px[(rad_y0 + b / RAD_W) * GUI_W + rad_x0 + b % RAD_W];
            int bx = ex - RAD_M, by = ey - RAD_M;
            int vis = bx >= 0 && by >= 0 && bx < RAD_W && by < RAD_H && rad_vis[by * RAD_W + bx];
            uint8_t a = 1;
            if (!vis) {
                a = rad_near[e];
                for (int k = -RAD_S; k <= RAD_S && a; k++) a = orow[(ey + RAD_S + k) * OW + ex + RAD_S];
            }
            rad_alpha[e] = a;
        }
    for (int i = 0; i < RAD_W * RAD_H; i++)
        if (rad_vis[i]) mask[(rad_y0 + i / RAD_W) * GUI_W + rad_x0 + i % RAD_W] = 3;
    rad_top_x = D8(MAP_DISPLAY + MD_TOP_X);
    rad_top_y = D8(MAP_DISPLAY + MD_TOP_X + 1);
    rad_valid = 1;
}

/* the layer's place for this picture: the view shown (the newest frame's,
 * moved back by the glide's fx_shift) against the corner it was drawn with */
static void radar_place(TbScreenView *v)
{
    v->radar = NULL;
    if (!rad_valid) return;
    double ox, oy;
    radar_centre(&ox, &oy);
    double sx = -fx_shift_x, sy = -fx_shift_y;
    double tx_ = (int16_t)D16(MAP_DISPLAY) - 0x26 + ox + (sx / 32 + sy / 16) / 2;
    double ty_ = (int16_t)D16(MAP_DISPLAY + 2) - 0x30 + oy + (sy / 16 - sx / 32) / 2;
    double rx = fmod(tx_ - rad_top_x, 128), ry = fmod(ty_ - rad_top_y, 128);
    if (rx >= 64) rx -= 128; else if (rx < -64) rx += 128;
    if (ry >= 64) ry -= 128; else if (ry < -64) ry += 128;
    double px = -(rx - ry), py = -(rx + ry) / 2;
    if (fabs(px) > RAD_S || fabs(py) > RAD_S) px = py = 0;   /* a jump: the minimap catches up */
    v->radar = rad_layer;
    v->radar_alpha = rad_alpha;
    v->radar_x = rad_x0 - RAD_M;
    v->radar_y = rad_y0 - RAD_M;
    v->radar_w = RL_W;
    v->radar_h = RL_H;
    v->radar_dx = (float)px;
    v->radar_dy = (float)py;
}

/* lbScreenBeforePresent: animate the crop, build the GUI mask */
void zoom_before_present(void)
{
    if (!level_active || mode != MODE_MODERN) return;
    uint64_t now = SDL_GetTicksNS();
    double dt = last_ns ? (now - last_ns) / 1e9 : 0;
    last_ns = now;
    if (dt > 0.1) dt = 0.1;
    double f = 1 - exp(-dt / 0.07);
    double ccx = cx + cw / 2, ccy = cy + ch / 2, tcx = tx + tw / 2, tcy = ty + th / 2;
    ccx += (tcx - ccx) * f;
    ccy += (tcy - ccy) * f;
    cw = exp(log(cw) + (log(tw) - log(cw)) * f);
    ch = cw * th / tw;
    cx = ccx - cw / 2;
    cy = ccy - ch / 2;
    if (fabs(cw - tw) < 0.3 && fabs(cx - tx) < 0.3 && fabs(cy - ty) < 0.3) {
        cx = tx; cy = ty; cw = tw; ch = th;
        if (shrink_rows) {
            pending_rows = shrink_rows;
            shrink_rows = 0;
        }
    }
    TbScreenView *v = &lbScreenView;
    /* the cursor layer: the game's cursor bitmap, at the window's pointer */
    const uint8_t *spr = (const uint8_t *)(uintptr_t)D32(CURSOR_SPRITE);
    if (cursor_layer_on() && spr) {
        v->cursor = (const unsigned char *)(uintptr_t)(g_data_base + CURSOR_PIXELS);
        v->cursor_w = spr[4];
        v->cursor_h = spr[5];
        v->cursor_off_x = (int32_t)D32(CURSOR_OFF_X);
        v->cursor_off_y = (int32_t)D32(CURSOR_OFF_Y);
        v->cursor_scale = cursor_scale;
    } else
        v->cursor = NULL;
    v->msg = msg_buf && (msg_used || msg_age < 3) ? msg_buf : NULL;
    v->box = cursor_layer_on() && (box_on || box_age < 3);
    v->box_x0 = box_x0; v->box_y0 = box_y0; v->box_x1 = box_x1; v->box_y1 = box_y1;
    v->box_colour = (unsigned char)box_colour;
    v->msg_w = msg_w;
    v->msg_h = BASE_ROWS;
    v->gui_rows = BASE_ROWS;
    v->view_w = (float)width_for(BASE_ROWS);   /* the canvas has a margin round the view */
    v->view_h = BASE_ROWS;
    v->crop_x = (float)cx;
    v->crop_y = (float)cy;
    v->crop_w = (float)cw;
    v->crop_h = (float)ch;
    {   /* zoomed in, the map scrolls as fast across the screen as at 1x */
        double z = ch > 0 ? BASE_ROWS / ch : 1;
        map_scroll_zoom = z > 1 ? (float)(1 / z) : 1.0f;
    }
    /* the GUI layer, unless the canvas is shown 1:1 at the base scale */
    int w = (int)D32(LBD_PHYS_W), h = (int)D32(LBD_PHYS_H);
    const uint8_t *ps = (const uint8_t *)(uintptr_t)D32(LBD_PHYS_SCREEN);
    /* at 1x the panel is just part of the screen, unless a box is drawn
     * over the map: then the GUI layer is needed to cover it */
    int base = h == BASE_ROWS && cx == 0 && cy == 0 && cw == w && ch == h && !v->box && !panel_fit;
    v->gui_panel_rows = panel_fit ? (float)GUI_H : 0;
    if (!in_tween && !lbScreenSwapping) radar_follow(0);
    if (base || !ps || w < GUI_W || h < GUI_H || w != canvas_w || h != canvas_h) {
        v->gui_w = 0;
        v->radar = NULL;
        if (!in_tween && !lbScreenSwapping && ps && w == canvas_w && h == canvas_h) glide_frame((uint8_t *)ps, w, h);
        return;
    }
    /* not in LbScreenSwap's call: the physical screen still holds the last
     * picture (maybe a glided one). The panel is split only from a frame the
     * game drew (its map was just snapshot): a present of the same frame
     * again (the level's fade-in changes only the palette) would split the
     * frame already split, its panel taken out, and the panel was gone until
     * the fade ended. */
    if (!in_tween && !lbScreenSwapping) {
        if (snap_fresh) {
            panel_split((uint8_t *)ps, w);
            strip_fill((uint8_t *)ps, w, h);
        }
        glide_frame((uint8_t *)ps, w, h);
    }
    radar_place(v);   /* the minimap layer, moved with the glide */
    v->gui_src = gui_px;
    v->gui_w = GUI_W;
    v->gui_h = GUI_H;
    v->gui_rows = BASE_ROWS;
    v->gui_mask = mask;
}

/* The message layer: a buffer of the 1x canvas size (msg_w x BASE_ROWS,
 * 0xfe = transparent) that the presenter shows at the GUI scale
 * (lbScreenView.msg). In a modern-mode level two things are drawn into it
 * instead of WScreen, where they scaled and moved with the map zoom:
 *
 *  - the level messages at the top ("LEVEL COMPLETE. PRESS RETURN", the
 *    engineer's reports, ...): text objects (0xd440, the message display's is
 *    at data 0x5278) whose drawer renders them with the font renderer 0x5f120
 *    (eax = font state = object + 0x36, edx = x, ebx = y, ecx = text) at
 *    0xd6e0. The game centres the text over the map area of its canvas; it is
 *    moved to the same place over the 1x canvas. Other text objects (the help
 *    bubble's, the panel's) go through the same call and are left alone;
 *  - the help bubble (help mode, a click on a building or plant): its drawer
 *    (0x14c60, called once at 0x134a0) centres it on the 640x480 screen and
 *    draws the frame, the picture (a direct copy into WScreen) and two text
 *    objects into a text window. WScreen points into the layer at the offset
 *    that centres a 640x480 screen in it, with the layer's pitch, so all of
 *    it lands centred at the GUI scale. In the map canvas it had covered the
 *    panel edge (pieces of it showed at the GUI scale through the panel mask)
 *    and its text, sent to the message layer, had ended up at the top left.
 *
 * The game redraws them about 30 times a second, so at 60 fps not on every
 * frame: the last picture stays up until the next draw, and the layer goes
 * away when no draw came for 3 presents. */
#define MSG_DRAW_CALL 0xd6e0      /* call 0x5f120 in the text object drawer 0xd440 */
#define MSG_DISPLAY   0x5278      /* the message display's text object */
#define HELP_DRAW_CALL 0x134a0    /* call 0x14c60 (eax = the help bubble, data 0x80bfc) */
#define HELP_ACTIVE   0x48        /* byte: the bubble is up */
#define HELP_SPRITES  0x85900     /* -> sprite table; +0x5a: the bubble frame (+4 width) */
#define HELP_PANEL_EDGE 128       /* the panel's right edge beside the bubble (1x canvas) */
/* in the message layer's pixels: the fitted panel is BASE_ROWS / GUI_H larger */
#define HELP_EDGE (panel_fit ? HELP_PANEL_EDGE * BASE_ROWS / GUI_H : HELP_PANEL_EDGE)
#define HELP_GAP      5
#define LBD_STRUCT    0x9ca58     /* lbDisplay, 118 bytes */
#define SPRITE_CLIP   0x148e4     /* 0x5ee60's clip window (x, y, w, h as words) */

/* Starts a picture in the message layer if this is the first draw since the
 * last present; saves lbDisplay and the sprite clip and points WScreen at
 * (x0, y0) of the layer, w x h. 0: no layer, draw as usual. */
static uint8_t msg_lbd[118], msg_clip[28];
static int msg_redirect(int x0, int y0, int w, int h)
{
    if (!msg_buf) {
        msg_w = width_for(BASE_ROWS);
        msg_buf = malloc((size_t)msg_w * BASE_ROWS);
        if (!msg_buf) return 0;
    }
    if (!msg_used)
        memset(msg_buf, 0xfe, (size_t)msg_w * BASE_ROWS);
    memcpy(msg_lbd, DPTR(LBD_STRUCT), sizeof msg_lbd);
    memcpy(msg_clip, DPTR(SPRITE_CLIP), sizeof msg_clip);
    D32(LBD_WSCREEN) = (uint32_t)(uintptr_t)(msg_buf + (size_t)y0 * msg_w + x0);
    D32(LBD_GFX_W) = (uint32_t)msg_w;   /* the pitch */
    D32(LBD_GFX_H) = (uint32_t)h;
    GAME_CALL(0x86338, 0, 0, (uint32_t)w, (uint32_t)h);   /* graphics window */
    GAME_CALL(0x5ee60, 0, 0, (uint32_t)w, (uint32_t)h);   /* sprite clip */
    return 1;
}
static void msg_restore(void)
{
    memcpy(DPTR(LBD_STRUCT), msg_lbd, sizeof msg_lbd);
    memcpy(DPTR(SPRITE_CLIP), msg_clip, sizeof msg_clip);
    msg_used = 1;
}

uint32_t zoom_msg_text(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_msg_text(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (!cursor_layer_on() || a != g_data_base + MSG_DISPLAY + 0x36 || !msg_redirect(0, 0, width_for(BASE_ROWS), BASE_ROWS))
        return GAME_CALL(0x5f120, a, d, b, c);
    int x = (int32_t)d + (msg_w - canvas_w) / 2;
    uint32_t r = GAME_CALL(0x5f120, a, (uint32_t)x, b, c);
    msg_restore();
    return r;
}

uint32_t zoom_help_draw(uint32_t a);
uint32_t zoom_help_draw(uint32_t a)
{
    if (!cursor_layer_on() || !*(uint8_t *)(uintptr_t)(a + HELP_ACTIVE))
        return GAME_CALL(0x14c60, a, 0, 0, 0);
    /* The game puts the bubble at x = 320 - width / 2 of its 640x480 screen;
     * the view moves so that its left edge is HELP_GAP px right of the panel,
     * vertically centred. The offset may be negative: the view then starts
     * before the row, but the bubble itself stays inside the layer. */
    int w = width_for(BASE_ROWS);
    uint32_t spr = *(uint32_t *)(uintptr_t)(D32(HELP_SPRITES) + 0x5a);
    int bw = spr ? *(int16_t *)(uintptr_t)(spr + 4) : 0;
    int bx = 320 - bw / 2;
    int ox = HELP_EDGE + HELP_GAP - bx;
    if (ox + bx + bw > w) ox = w - bx - bw;
    if (bw <= 0 || ox + bx < 0 || !msg_redirect(ox, (BASE_ROWS - 480) / 2, 640, 480))
        return GAME_CALL(0x14c60, a, 0, 0, 0);
    uint32_t r = GAME_CALL(0x14c60, a, 0, 0, 0);
    msg_restore();
    return r;
}

/* The tooltip (0x518b0: the panel's gadget help, the names of things under
 * the pointer). It sets and draws at once: a box (0x86a10, twice) and the
 * text in the 9 px font (0x5f120, template 0x86b68) at the pointer
 * (gw_pointer_xy, data 0x17465), kept inside the screen width (0x9ca78).
 * Drawn into WScreen, a tooltip that reached over the panel's edge was cut
 * in two: the part in the panel shown at the GUI scale, the rest at the
 * map's. In a modern-mode level it goes to the message layer, at the window
 * pointer's position there. */
#define TIP_FUNC      0x518b0
#define POINTER_XY    0x17465
static void *orig_tip;
uint32_t zoom_tip(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_tip(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    long mx, my;
    if (!cursor_layer_on() || !LbScreenPointerToMsg(&mx, &my) ||
        !msg_redirect(0, 0, width_for(BASE_ROWS), BASE_ROWS))
        return wc_call(orig_tip, a, d, b, c);
    uint32_t keep = D32(POINTER_XY);
    D16(POINTER_XY) = (uint16_t)(mx < 0 ? 0 : mx);
    D16(POINTER_XY + 2) = (uint16_t)(my < 0 ? 0 : my);
    uint32_t r = wc_call(orig_tip, a, d, b, c);
    D32(POINTER_XY) = keep;
    msg_restore();
    return r;
}

/* The drag-select box. The level draw (0xe000) draws it with
 * LbDrawBoxCoords (0x86ad0) at 0xe097, relative to the map's graphics window
 * (x = leftEdge), so it was cut off at the panel; zoomed out, the part in the
 * panel area (the GUI layer's mask) was even shown at the GUI scale. In a
 * modern-mode level the call only records the box, and the presenter draws
 * it through the map's crop under the GUI layer (lbScreenView.box): dragged
 * over the panel, it goes on under the panel to the pointer. */
#define BOX_DRAW_CALL 0xe097
#define DRAG_DRAW_CALL 0x12f92   /* call 0xe000 (eax = the drag object) in the level draw */

/* 0x12f92: the level draw calls the drag object's draw (0xe000); its
 * address is kept, so a canvas switch can move the box's corners. */
uint32_t zoom_drag_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_drag_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    drag_obj = a;
    return GAME_CALL(0xe000, a, d, b, c);
}
uint32_t zoom_box_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t zoom_box_draw(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint32_t colour = *(uint8_t *)(uintptr_t)(g_data_base + 0x86a4d);   /* what 0xe07b pushes */
    int ox = (int)D32(LBD_GWIN_X), oy = (int)D32(LBD_GWIN_X + 4);
    int x0 = (int32_t)a, y0 = (int32_t)d, x1 = (int32_t)b, y1 = (int32_t)c, t;
    if (x0 > x1) { t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { t = y0; y0 = y1; y1 = t; }
    if (!cursor_layer_on()) {
        /* not in a level: draw it into WScreen as the game would (outline,
         * clipped to the graphics window) */
        uint8_t *ws = (uint8_t *)(uintptr_t)D32(LBD_WSCREEN);
        int pitch = (int)D32(LBD_GFX_W), ww = (int)D32(LBD_GWIN_X + 8), wh = (int)D32(LBD_GWIN_X + 12);
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                if ((y == y0 || y == y1 || x == x0 || x == x1) && x >= 0 && y >= 0 && x < ww && y < wh)
                    ws[(oy + y) * pitch + ox + x] = (uint8_t)colour;
        return 1;
    }
    box_x0 = x0 + ox; box_y0 = y0 + oy;
    box_x1 = x1 + ox; box_y1 = y1 + oy;
    box_colour = (int)colour;
    box_on = 1;
    return 1;
}

void zoom_install(void)
{
    lbMouseWheel = wheel;   /* the panel's lists in every view; zoom in modern */
    extern char wct_zoom_menu_draw[], wct_zoom_menu_clip[];
    hook_call(MENU_DRAW_CALL, wct_zoom_menu_draw, 0x10210);
    hook_call(MENU_CLIP_CALL, wct_zoom_menu_clip, 0x86338);
    if (mode == MODE_MODERN) {
        lbScreenAfterPresent = zoom_after_present;
        const char *g = getenv("GWPORT_GLIDE");   /* 0: plain in-between pictures */
        glide_on = !(g && g[0] == '0');
        /* in-between pictures, up to the display's refresh rate (the
         * cursor and the scrolling at that rate whatever the game speed);
         * GWPORT_PRESENT_FPS=N caps them at N, 0 = off */
        const char *e = getenv("GWPORT_PRESENT_FPS");
        if (!e || !*e || atoi(e) > 0) {
            lbScreenTween = zoom_tween;
            lbScreenTweenRate = e && *e ? (unsigned)atoi(e) : 1000;
        }
        e = getenv("GWPORT_PANEL");
        panel_fit = e && !_stricmp(e, "fit");
        e = getenv("GWPORT_CURSOR_SCALE");   /* cursor size: 1, 2, ... x the GUI scale */
        if (e && atof(e) > 0) cursor_scale = (float)atof(e);
        extern char wct_zoom_cursor_draw[];
        static const uint8_t draw[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x83, 0xec, 0x18};
        orig_cursor_draw = hook_wrap(0x92340, wct_zoom_cursor_draw, sizeof draw, draw, sizeof draw);
        extern char wct_zoom_mouse_place[];
        static const uint8_t place[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x83, 0xec, 0x08};
        orig_mouse_place = hook_wrap(0x916f0, wct_zoom_mouse_place, sizeof place, place, sizeof place);
        extern char wct_zoom_tip[];
        static const uint8_t tip[] = {0x51, 0x56, 0x57, 0x55, 0x83, 0xec, 0x1c};
        orig_tip = hook_wrap(TIP_FUNC, wct_zoom_tip, sizeof tip, tip, sizeof tip);
        extern char wct_zoom_msg_text[];
        hook_call(MSG_DRAW_CALL, wct_zoom_msg_text, 0x5f120);
        extern char wct_zoom_help_draw[];
        hook_call(HELP_DRAW_CALL, wct_zoom_help_draw, 0x14c60);
        extern char wct_zoom_box_draw[];
        hook_call(BOX_DRAW_CALL, wct_zoom_box_draw, 0x86ad0);
        extern char wct_zoom_drag_draw[];
        hook_call(DRAG_DRAW_CALL, wct_zoom_drag_draw, 0xe000);
    }
}
