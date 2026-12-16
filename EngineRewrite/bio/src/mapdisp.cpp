/******************************************************************************/
// Free implementation of Bullfrog's GeneWars strategy game.
/******************************************************************************/
/** @file mapdisp.cpp
 *     Implementation of related functions.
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
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "mapdisp.hpp"

#include "map.hpp"
#include "sndsample.hpp"
#include "data.hpp"
#include "bfscreen.h"
#include "drawsprr.h"
#include "poly.h"
#include "bfkeybd.h"

/* Functions of GW.EXE v1.1 that are not rewritten yet; the port links these
 * names to the original code (docs/gw_v11_symbols.md). */
extern "C" {
void MapDisplay_draw_column(MapDisplay *md, SLONG col, SLONG y0, SLONG y1);
void MapDisplay_draw_delta_column(MapDisplay *md, SLONG col, SLONG y0, SLONG y1,
    SLONG *ymin, SLONG *ymax);
void MapDisplay_SelectAmbientSound(MapDisplay *md);
void MapDisplay_StaticSetZones(MapDisplay *md);
void MapDisplay_DrawMapSprites(MapDisplay *md);
/* mapxy_to_screenxy() of bioeng, under a C name */
void gw_mapxy_to_screenxy(SLONG *sx, SLONG *sy, SWORD x, SWORD y);
/* FlatMap::UpdateGridTile(GridTile *) and IsoMapBuffer::UpdateXY(XY) */
void gw_FlatMap_UpdateGridTile(FlatMap *fm, UBYTE *tile);
void gw_IsoMapBuffer_UpdateXY(IsoMapBuffer *im, ULONG xy);
/* find_mapxy() of bioeng, under a C name */
void gw_find_mapxy(SWORD *x, SWORD *y, SLONG sx, SLONG sy);
/* bio.grid: 128 x 128 GridTiles of 14 bytes (the BioGame layout in
 * EngineRewrite does not match v1.1 yet, so it is addressed directly) */
extern UBYTE gw_grid[];
/* ScrollHandler ignores input while gw_currentIFC (the interface in use) is
 * gw_ifcPls (the level) and bit 0 of gw_unk_85e1d is set (meaning unknown) */
extern void *gw_currentIFC;
extern UBYTE gw_ifcPls[];
extern UBYTE gw_unk_85e1d;
/* IFCBase::fullCopyToVRAM: the whole screen is copied to VRAM this frame */
extern UBYTE IFCBase_fullCopyToVRAM;
/* pointer position on the screen, as sampled by the game's input code */
extern XY gw_pointer_xy;
}

#define GRID_TILE_SIZE 14
#define GRID_SIZE 128

void MapDisplay::draw_column(SLONG col, SLONG y0, SLONG y1)
{
    MapDisplay_draw_column(this, col, y0, y1);
}

void MapDisplay::draw_delta_column(SLONG col, SLONG y0, SLONG y1, SLONG &ymin, SLONG &ymax)
{
    MapDisplay_draw_delta_column(this, col, y0, y1, &ymin, &ymax);
}

/* Screen geometry. v1.1 hard-codes 640 x 480: the row pitch of WScreen and
 * of the background buffer b_screen (in which the map wraps around: a torus
 * from x = leftEdge to the pitch and from y = 0 to the height), 20 x 15
 * blocks of 32 pixels in refresh_HR, and 20 map columns. The rewritten code
 * takes the pitch and height from the screen mode instead; at 640 x 480 it
 * behaves exactly as the original. */
static inline SLONG screen_pitch() { return lbDisplay.GraphicsScreenWidth; }
static inline SLONG screen_height() { return lbDisplay.GraphicsScreenHeight; }
/** True for the 640 x 480 layout that refresh_HR (20 x 15 blocks) covers */
static inline bool screen_is_classic() { return screen_pitch() == 640 && screen_height() == 480; }

#define BLOCK_SIZE 32
/** Map columns on the screen (20 at 640 wide) */
static inline SLONG screen_cols() { return screen_pitch() / BLOCK_SIZE; }
#define REFRESH_COLS 20
#define REFRESH_ROWS 15

/** v1.1 keeps refresh_HR (20 x 15 bytes) at data 0x9cbf8, right before the
 * mouse and screen state. The sprite drawers mark cell (y / 32) * 20 + x / 32
 * for any point on the screen, so a screen taller than 480 writes past the
 * table (at 1080 rows into the mouse handler's remainders at 0x9ce24). The
 * port points every game reference at this table instead, which has room for
 * 3840 x 2160 (row 67 * 20 + column 119). Cells past 15 x 20 are only ever
 * written and compared by those drawers. */
extern "C" { char unsigned refresh_HR[80][REFRESH_COLS]; }
/** Map columns covered by the side panel when it is shown (leftEdge != 0) */
#define PANEL_COLS 4

/** Map column redraw flags. v1.1 keeps 20 in MapDisplay::refreshColumns;
 * columns past those (wider screens) are kept here. */
#define MAX_SCREEN_COLS 128
static MapRefreshColumn extra_refresh_columns[MAX_SCREEN_COLS - REFRESH_COLS];

static inline MapRefreshColumn get_refresh_column(const MapDisplay *md, int col)
{
    return (col < REFRESH_COLS) ? md->refreshColumns[col] : extra_refresh_columns[col - REFRESH_COLS];
}

static inline void set_refresh_column(MapDisplay *md, int col, MapRefreshColumn kind)
{
    if (col < REFRESH_COLS)
        md->refreshColumns[col] = kind;
    else
        extra_refresh_columns[col - REFRESH_COLS] = kind;
}

/** Copies `rows` rows of `width` bytes between two buffers of the same pitch */
static void copy_rows(UBYTE *dst, const UBYTE *src, SLONG width, SLONG rows, SLONG pitch)
{
    for (SLONG r = 0; r < rows; r++)
        memcpy(dst + r * pitch, src + r * pitch, width);
}

/** Marks rows first_row..last_row of a refresh_HR column as needing a copy. */
static void mark_column_refresh(UBYTE col, SLONG first_row, SLONG last_row)
{
    if (col >= REFRESH_COLS)   /* refresh_HR covers 640 x 480 only */
        return;
    for (SLONG row = first_row; row <= last_row; row++)
        if (refresh_HR[row][col] <= 2)
            refresh_HR[row][col] = 2;
}

BBOOL MapDisplay::CanSelectThing()
{
// code at 0001:00056cd4
}

void MapDisplay::SetModified()
{
// code at 0001:00056cb0
}

void MapDisplay::ClearModified()
{
// code at 0001:00056c8c
}

/* v1.1 0x6cf90 (no callers there; the game inlines it): raises a column's
 * redraw flag to at least `kind`. */
void MapDisplay::SetRefreshColumn(UBYTE col, MapRefreshColumn kind)
{
    MapRefreshColumn cur = get_refresh_column(this, col);
    set_refresh_column(this, col, (cur > kind) ? cur : kind);
}

void MapDisplay::Init()
{
// code at 0001:00052c14
}

void MapDisplay::Free()
{
// code at 0001:00052caa
}

void MapDisplay::SetFullScreen()
{
// code at 0001:00052ce9
}

void MapDisplay::ClearFullScreen()
{
// code at 0001:00052d6a
}

void MapDisplay::SetPanelRefreshZones()
{
// code at 0001:00052e4b
}

void MapDisplay::CenterOn( XY )
{
// code at 0001:00052ec8
}

XY MapDisplay::GetDisplayCenter()
{
// code at 0001:00052f87
}

void MapDisplay::SelectAmbientSound()
{
    MapDisplay_SelectAmbientSound(this);
}

MapBucketThing * MapDisplay::PutThingInBucket( Thing * )
{
// code at 0001:00053135
}

void MapDisplay::StaticSetZones()
{
    MapDisplay_StaticSetZones(this);
}

void MapDisplay::DrawMapSprites()
{
    MapDisplay_DrawMapSprites(this);
}

void MapDisplay::RefreshRadar()
{
// code at 0001:00053c45
}

/* v1.1 0x69510: after scrolling up, draws the top n rows of every map
 * column into b_screen (split at both wraps of the torus). */
void MapDisplay::DrawTopRow(SWORD n)
{
    SLONG pitch = screen_pitch(), cols = screen_cols();
    SWORD a = (n < other.y) ? n : other.y;   /* rows before the vertical wrap */
    int c0 = (leftEdge == 0) ? 0 : PANEL_COLS;
    int cend = (UBYTE)(other.x / BLOCK_SIZE + c0);   /* columns before the horizontal wrap */

    setup_vecs(b_screen + scroll.y * pitch + (scroll.x - leftEdge), 0, 0, other.x + leftEdge, a);
    for (int c = c0; c < cend; c++)
        draw_column(c, 0, a);
    if (a < n) {
        setup_vecs(b_screen + (scroll.x - leftEdge), 0, 0, other.x + leftEdge, n - a);
        for (int c = c0; c < cend; c++)
            draw_column(c, a, n);
    }
    if (scroll.x > leftEdge) {
        setup_vecs(b_screen + scroll.y * pitch + scroll.x - pitch, 0, 0, pitch, a);
        for (int c = cend; c < cols; c++)
            draw_column(c, 0, a);
        if (a < n) {
            setup_vecs(b_screen + scroll.x - pitch, 0, 0, pitch, n - a);
            for (int c = cend; c < cols; c++)
                draw_column(c, a, n);
        }
    }
}

/* v1.1 0x696f0: after scrolling down, draws the bottom n rows of every
 * map column into b_screen. */
void MapDisplay::DrawBottomRow(SWORD n)
{
    SLONG pitch = screen_pitch(), cols = screen_cols(), gh = screen_height();
    int c0 = (leftEdge == 0) ? 0 : PANEL_COLS;
    int cend = (UBYTE)(other.x / BLOCK_SIZE + c0);
    SWORD a;          /* rows above the vertical wrap point */
    SWORD rest = 0;   /* rows below it */

    for (int part = 0; part < 2; part++) {
        /* part 0: columns before the horizontal wrap, part 1: after it */
        if (part == 1 && scroll.x <= leftEdge)
            break;
        int first = (part == 0) ? c0 : cend;
        int last = (part == 0) ? cend : cols;
        SLONG x = (part == 0) ? scroll.x - leftEdge : scroll.x - pitch;
        SLONG width = (part == 0) ? other.x + leftEdge : pitch;
        if (scroll.y != 0) {
            a = (scroll.y < n) ? scroll.y : n;
            rest = n - a;
            if (rest != 0) {
                setup_vecs(b_screen + (gh - rest) * pitch + x, 0, 0, width, rest);
                for (int c = first; c < last; c++)
                    draw_column(c, other.y - rest, other.y);
            }
            setup_vecs(b_screen + (scroll.y - a) * pitch + x, 0, 0, width, a);
        } else {
            a = n;
            setup_vecs(b_screen + (gh - n) * pitch + x, 0, 0, width, n);
        }
        for (int c = first; c < last; c++)
            draw_column(c, gh - a, gh);
    }
}

/* v1.1 0x699e0: after scrolling left, draws the n leftmost map columns
 * into b_screen and clears their redraw flags. */
void MapDisplay::DrawLeftColumn(UBYTE n)
{
    SLONG pitch = screen_pitch(), gw = screen_pitch(), gh = screen_height();
    int c0 = (leftEdge == 0) ? 0 : PANEL_COLS;
    for (int part = 0; part < 2; part++) {
        /* part 0: rows before the vertical wrap, part 1: after it */
        if (part == 1 && scroll.y == 0)
            break;
        SLONG row = (part == 0) ? scroll.y : 0;
        SLONG height = (part == 0) ? other.y : scroll.y;
        for (int c = c0; c < c0 + n; c++) {
            if (c * BLOCK_SIZE + scroll.x - leftEdge < gw)
                setup_vecs(b_screen + row * pitch + scroll.x - leftEdge, 0, 0, other.x + leftEdge, height);
            else
                setup_vecs(b_screen + row * pitch + scroll.x - pitch, 0, 0, pitch, height);
            if (part == 0) {
                draw_column(c, 0, other.y);
                set_refresh_column(this, c, RC_NODRAW);
            } else {
                draw_column(c, other.y, gh);
            }
        }
    }
}

/* v1.1 0x69b80: after scrolling right, draws the n rightmost map columns
 * into b_screen and clears their redraw flags. */
void MapDisplay::DrawRightColumn(UBYTE n)
{
    SLONG pitch = screen_pitch(), cols = screen_cols(), gh = screen_height();
    for (int part = 0; part < 2; part++) {
        if (part == 1 && scroll.y == 0)
            break;
        SLONG row = (part == 0) ? scroll.y : 0;
        SLONG height = (part == 0) ? other.y : scroll.y;
        for (int c = 0; c < n; c++) {
            int col = cols - 1 - c;
            if (scroll.x - c * BLOCK_SIZE > leftEdge)
                setup_vecs(b_screen + row * pitch + scroll.x - pitch, 0, 0, pitch, height);
            else
                setup_vecs(b_screen + row * pitch + scroll.x - leftEdge, 0, 0, other.x + leftEdge, height);
            if (part == 0) {
                draw_column(col, 0, other.y);
                set_refresh_column(this, col, RC_NODRAW);
            } else {
                draw_column(col, other.y, gh);
            }
        }
    }
}

void MapDisplay::ForceRedraw()
{
// code at 0001:00054774
}

/* v1.1 0x69dd0: scrolls the map one step when an arrow key is down or the
 * pointer touches a screen edge (isometric: up = -x -y, right = +x -y).
 * Moves win (wrapping at 128 tiles), moves the view in the b_screen torus
 * and draws the uncovered edge. Returns true when it scrolled. */
/* Port addition: scroll speed. 2 = fast (one step every turn, as v1.1),
 * 1 = medium (two turns of three), 0 = slow (every second turn), times
 * map_scroll_zoom (the port's zoom: 1 / zoom when zoomed in, so the map
 * crosses the screen as fast as at 1x), times SCROLL_VERTICAL for straight
 * up and down (a step there is 32 px of 540 rows, 5.9 % of the view, against
 * 64 of about 832, 7.7 %, sideways). A counter gives any rate: a turn
 * without a step is handled like a turn without a scroll key; up to four
 * steps in one turn. map_scroll_rate: the canvas pixels per turn this
 * gives along the scroll (0 when not scrolling), for the port's glide.
 * The steps are per turn, so the rate is scaled by SCROLL_REF_TPS over the
 * game speed (lbFrameRateLimit): each scroll setting crosses the map as
 * fast at 30, 45 and 60 turns a second, and under the turbo key. */
#define SCROLL_VERTICAL 1.25f
#define SCROLL_REF_TPS 60.0f
extern "C" { SLONG map_scroll_speed = 2; float map_scroll_zoom = 1.0f; float map_scroll_rate; }
/* Port addition: 0 = the pointer on a screen edge does not scroll (the keys
 * still do); set by the port from GWPORT_EDGE_SCROLL */
extern "C" { SLONG map_edge_scroll = 1; }
/* Port addition: tiles added to the minimap's top corner (win - (0x26,
 * 0x30) in v1.1, for a 640 x 480 view), so the minimap stays centred on the
 * map shown at any canvas size and zoom (set by the port's zoom.c) */
extern "C" { SLONG map_radar_dx, map_radar_dy; }

BBOOL MapDisplay::ScrollHandler()
{
    static const XY dir_step[8] = {
        {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1} };   /* v1.1 0x62c0 */
    static const XY pixel_step[8] = {
        {32, -16}, {64, 0}, {32, 16}, {0, 32}, {-32, 16}, {-64, 0}, {-32, -16}, {0, -32} };   /* 0x62e0 */
    SLONG pitch = screen_pitch(), height = screen_height();
    SWORD dx = 0, dy = 0;

    flags &= ~0x20;
    if (!(gw_currentIFC == gw_ifcPls && (gw_unk_85e1d & 1))) {
        BBOOL e = map_edge_scroll != 0;
        if (lbKeyOn[0xC8] || (e && gw_pointer_xy.y == 0)) { dx--; dy--; }            /* up */
        if (lbKeyOn[0xD0] || (e && gw_pointer_xy.y == height - 1)) { dx++; dy++; }   /* down */
        if (lbKeyOn[0xCD] || (e && gw_pointer_xy.x == pitch - 1)) { dx++; dy--; }    /* right */
        if (lbKeyOn[0xCB] || (e && gw_pointer_xy.x == 0)) { dx--; dy++; }            /* left */
        if (dx < -1) dx = -1; else if (dx > 1) dx = 1;
        if (dy < -1) dy = -1; else if (dy > 1) dy = 1;
    }
    int dir = 8;
    if (dx != 0 || dy != 0) {
        for (dir = 0; dir < 8; dir++)
            if (dir_step[dir].x == dx && dir_step[dir].y == dy)
                break;
    }
    static float acc;
    int steps = 0;
    if (dir == 8) {
        acc = 0.999f;   /* the next press steps at once */
        map_scroll_rate = 0;
    } else {
        static const float speed_f[3] = {0.5f, 2.0f / 3.0f, 1.0f};
        int sp = map_scroll_speed < 0 ? 0 : map_scroll_speed > 2 ? 2 : (int)map_scroll_speed;
        float f = speed_f[sp] * map_scroll_zoom;
        if (dir == 3 || dir == 7) f *= SCROLL_VERTICAL;
        if (lbFrameRateLimit) f *= SCROLL_REF_TPS / (float)lbFrameRateLimit;
        if (f > 4.0f) f = 4.0f;
        acc += f;
        steps = (int)acc;
        acc -= (float)steps;
        float px = (float)pixel_step[dir].x, py = (float)pixel_step[dir].y;
        map_scroll_rate = f * sqrtf(px * px + py * py);
    }
    if (steps == 0) {
        if (scrollCount > 0)
            scrollCount--;
        return false;
    }
    for (int k = 0; k < steps; k++) {
        win.x += dx;
        win.y += dy;
        if (win.x < 0) win.x += 128; else if (win.x >= 128) win.x -= 128;
        if (win.y < 0) win.y += 128; else if (win.y >= 128) win.y -= 128;
        Engine.BaseX = win.x;
        Engine.BaseY = win.y;

        scroll.x += pixel_step[dir].x;
        scroll.y += pixel_step[dir].y;
        if (scroll.x < (SLONG)leftEdge)
            scroll.x += pitch - leftEdge;
        else if (scroll.x >= pitch)
            scroll.x -= pitch - leftEdge;
        if (scroll.y < 0)
            scroll.y += height;
        else if (scroll.y >= height)
            scroll.y -= height;
        other.x = pitch - scroll.x;
        other.y = height - scroll.y;

        switch (dir) {
        case 0: DrawTopRow(16); DrawRightColumn(1); break;
        case 1: DrawRightColumn(2); break;
        case 2: DrawRightColumn(1); DrawBottomRow(16); break;
        case 3: DrawBottomRow(32); break;
        case 4: DrawLeftColumn(1); DrawBottomRow(16); break;
        case 5: DrawLeftColumn(2); break;
        case 6: DrawLeftColumn(1); DrawTopRow(16); break;
        case 7: DrawTopRow(32); break;
        }
    }
    scrollCount = 2;
    /* isoMap.topX / topY (private in IsoMapBuffer) */
    ((UBYTE *)&isoMap)[9] = (UBYTE)((UBYTE)win.x - 0x26 + map_radar_dx) & 0x7f;
    ((UBYTE *)&isoMap)[10] = (UBYTE)((UBYTE)win.y - 0x30 + map_radar_dy) & 0x7f;
    return true;
}

/* v1.1 0x6a1c0: a map point changed. When it is in view, the columns it
 * touches get RC_FLAGS at least (side <= 0: the column left of it, side >= 0:
 * its own), then the overview maps are updated. Returns true when a column
 * was flagged. */
BBOOL MapDisplay::RegisterPoint(XY p, SBYTE side)
{
    BBOOL flagged = false;
    SLONG sx, sy;
    gw_mapxy_to_screenxy(&sx, &sy, p.x, p.y);
    if ((SWORD)sx >= 0 && (SWORD)sx < screen_pitch() - (SLONG)leftEdge
        && (SWORD)sy >= 0 && (SWORD)sy < screen_height()) {
        sx += leftEdge;
        if (side <= 0) {
            SBYTE col = (SBYTE)(sx / BLOCK_SIZE - 1);
            if (col < 0)
                col = 0;
            SetRefreshColumn((UBYTE)col, RC_FLAGS);
            flagged = true;
        }
        if (side >= 0) {
            SBYTE col = (SBYTE)(sx / BLOCK_SIZE);
            if (col >= screen_cols())
                col = (SBYTE)(screen_cols() - 1);
            SetRefreshColumn((UBYTE)col, RC_FLAGS);
            flagged = true;
        }
    }
    flags |= 0x20;
    void *flat_data;   /* FlatMap::Valid(): its first field is non-null */
    memcpy(&flat_data, &flatMap, sizeof(flat_data));
    if (flat_data != NULL) {
        gw_FlatMap_UpdateGridTile(&flatMap, gw_grid + ((((p.y >> 8) & 0x7f) * GRID_SIZE)
            + ((p.x >> 8) & 0x7f)) * GRID_TILE_SIZE);
        ULONG xy;
        memcpy(&xy, &p, sizeof(xy));
        gw_IsoMapBuffer_UpdateXY(&isoMap, xy);
    }
    return flagged;
}

void MapDisplay::RegisterTopoPointChange(XY cor1)
{
// code at 0001:00054d43
}

void MapDisplay::RegisterPointChange(XY cor1)
{
// code at 0001:00054f04
}

void MapDisplay::RegisterBlockChange(XY cor1)
{
// code at 0001:00055146
}

void MapDisplay::RegisterFoundationGrid(XY cor1, UBYTE arg2)
{
// code at 0001:000551da
}

void MapDisplay::RefreshFoundationGrids()
{
// code at 0001:0005534d
}

void MapDisplay::DrawGlassTile(XY cor1, UBYTE arg2, BBOOL arg3)
{
// code at 0001:00055405
}

void MapDisplay::ProjectLine(XY cor1, XY cor2, ULONG arg3, MySprite *arg4, MyMinSprite *arg5)
{
// code at 0001:00055552
}

void MapDisplay::ProjectCircle(XY cor1, ULONG cor2, UBYTE arg3, MySprite *arg4, BBOOL arg5, MyMinSprite *arg6)
{
// code at 0001:00055946
}

/** Draws one 32-pixel map column into the background buffer. The buffer
 * wraps around: scroll is the position of the view's top left corner in it,
 * so a column may be drawn in two parts (rows from scroll.y down, then the
 * rows that wrapped to the top). RC_FLAGS redraws only the changed parts
 * (draw_delta_column reports the rows), otherwise the whole column.
 * GW.EXE v1.1 0x6c230. */
void MapDisplay::DrawSingleColumn(UBYTE col, MapRefreshColumn kind)
{
    SLONG ymin = 9999, ymax = -9999;
    UBYTE c = (leftEdge == 0) ? col : (UBYTE)(col - 4);
    SLONG gw = lbDisplay.GraphicsScreenWidth, gh = lbDisplay.GraphicsScreenHeight;

    for (int part = (scroll.y != 0) ? 0 : 1; part < 2; part++) {
        SLONG x = c * 32 + scroll.x;
        SLONG row = (part == 0) ? 0 : scroll.y;
        unsigned char *screen;
        SLONG width;
        if (x >= gw) {
            screen = b_screen + row * screen_pitch() + (scroll.x - screen_pitch());
            width = screen_pitch();
        } else {
            screen = b_screen + row * screen_pitch() + (scroll.x - (SLONG)leftEdge);
            width = other.x + (SLONG)leftEdge;
        }
        if (part == 0) {
            /* map rows other.y..gh-1 wrapped to the top of the buffer */
            setup_vecs(screen, 0, 0, width, scroll.y);
            if (kind == RC_FLAGS)
                draw_delta_column(col, other.y, gh, ymin, ymax);
            else
                draw_column(col, other.y, gh);
        } else {
            setup_vecs(screen, 0, 0, width, other.y);
            flags |= 4;
            if (kind == RC_FLAGS)
                draw_delta_column(col, 0, other.y, ymin, ymax);
            else
                draw_column(col, 0, other.y);
        }
    }
    flags &= ~4;

    if (kind != RC_FLAGS) {
        mark_column_refresh(col, 0, 14);
        return;
    }
    if (ymax == -9999)
        return;
    SLONG last = ymax / 32, first = ymin / 32;
    if (last > 14) last = 14;
    if (first < 0) first = 0;
    if (first <= last)
        mark_column_refresh(col, first, last);
}

/* v1.1 0x6c590: redraws the flagged map columns into b_screen, then points
 * the polygon renderer back at the whole WScreen. */
void MapDisplay::DrawRefreshColumns()
{
    for (int col = (leftEdge == 0) ? 0 : PANEL_COLS; col < screen_cols(); col++) {
        MapRefreshColumn kind = get_refresh_column(this, col);
        if (kind == RC_NODRAW)
            continue;
        DrawSingleColumn((UBYTE)col, kind);
        set_refresh_column(this, col, RC_NODRAW);
    }
    setup_vecs(lbDisplay.WScreen, 0, 0, lbDisplay.GraphicsScreenWidth, lbDisplay.GraphicsScreenHeight);
}

/* v1.1 0x6c610: the per-frame map draw. */
/* Port addition, for the presentation effects (port/src/fx.c): the view's
 * position in b_screen as last drawn, and the terrain under the side panel
 * (DrawUnderPanel's band: screen rows 480.., x < leftEdge, at the screen's
 * pitch; NULL when there is none). Together with b_screen they give the
 * terrain-only picture, which tells ground pixels from sprites. */
extern "C" {
SLONG map_fx_scroll_x, map_fx_scroll_y, map_fx_left;
SLONG map_fx_win_x, map_fx_win_y;   /* win (tiles): the world position */
ULONG map_fx_frame;
UBYTE *map_fx_band;
}

void MapDisplay::Draw()
{
    if (flags & 2)
        glassBuildingCounter = 3;
    else if (glassBuildingCounter > 0)
        glassBuildingCounter--;

    DrawRefreshColumns();

    /* map point under the middle of the view */
    SLONG gw = lbDisplay.GraphicsScreenWidth, gh = lbDisplay.GraphicsScreenHeight;
    XY c;
    gw_find_mapxy(&c.x, &c.y, (SLONG)leftEdge + ((gw - (SLONG)leftEdge) >> 1), gh >> 1);
    center = c;

    /* Outside 640x480 RefreshFromBScreen restores the whole view every frame
     * (refresh_HR covers 640x480 only), which also wipes the static sprites
     * (plants, buildings) that a still 640x480 view keeps on WScreen and
     * redraws only in dirty blocks. So every still frame is drawn like the
     * last frame of a scroll (scrollCount 1): DrawMapSprites then draws every
     * thing. The count is restored afterwards for ScrollHandler. */
    UBYTE saved_scroll_count = scrollCount;
    if (!screen_is_classic() && scrollCount == 0)
        scrollCount = 1;
    bool strip = StripSpritesBegin();

    if (scrollCount >= 2) {
        /* full refresh: copy the whole view, nothing left to patch up */
        FragCopyBScreenToWScreen();
        SelectAmbientSound();
        if (leftEdge != 0) {
            for (int row = 0; row < 15; row++)
                for (int col = 4; col < 20; col++)
                    refresh_HR[row][col] = 0;
        } else {
            memset(refresh_HR, 0, 15 * 20);
        }
        RefreshFromBScreen();
        if (strip) PanelSave();
    } else {
        RefreshFromBScreen();
        if (strip) PanelSave();
        StaticSetZones();
    }

    /* map point under the pointer */
    gw_find_mapxy(&cursor.x, &cursor.y, gw_pointer_xy.x, gw_pointer_xy.y);
    ptrG = (GridTile *)(gw_grid + ((((cursor.y >> 8) & 0x7f) * GRID_SIZE)
        + ((cursor.x >> 8) & 0x7f)) * GRID_TILE_SIZE);

    DrawUnderPanel();
    DrawMapSprites();
    if (strip) PanelRestore();
    scrollCount = saved_scroll_count;
    map_fx_scroll_x = scroll.x;   /* for the port's presentation effects */
    map_fx_scroll_y = scroll.y;
    map_fx_left = leftEdge;
    map_fx_win_x = win.x;
    map_fx_win_y = win.y;
    map_fx_frame++;
    /* v1.1 then calls 0x54c90(0x1aa20), which has no effect (it only
     * counts a register down), so it is left out. */
}

/* Port addition: in wide mode the side panel (screen x < leftEdge) ends at
 * y = 480 and the map view starts at x = leftEdge, so nothing drew the
 * area under the panel. Draw the terrain of screen columns 0..PANEL_COLS-1
 * for rows 480..height into a band buffer each frame (draw_column projects
 * a screen column and does not use leftEdge) and copy it under the panel. */
void MapDisplay::DrawUnderPanel()
{
    static UBYTE *band;
    static SLONG band_size;
    SLONG pitch = screen_pitch(), gh = screen_height();
    map_fx_band = NULL;
    if (screen_is_classic() || leftEdge == 0 || gh <= REFRESH_ROWS * BLOCK_SIZE)
        return;
    SLONG top = REFRESH_ROWS * BLOCK_SIZE, rows = gh - top, width = PANEL_COLS * BLOCK_SIZE;
    if (band_size < pitch * rows) {
        free(band);
        band_size = pitch * rows;
        band = (UBYTE *)calloc(1, band_size);
        if (!band) {
            band_size = 0;
            return;
        }
    }
    setup_vecs(band, 0, 0, width, rows);
    for (int col = 0; col < PANEL_COLS; col++)
        draw_column(col, top, gh);
    setup_vecs(lbDisplay.WScreen, 0, 0, pitch, gh);
    copy_rows(lbDisplay.WScreen + top * pitch, band, width, rows, pitch);
    map_fx_band = band;
}

/* Port addition: map sprites in the strip under the side panel (wide mode).
 * The port's patches (port/src/mapsprites.c) let StaticSetZones and
 * DrawMapSprites draw from screen x = 0 when map_strip_dx = leftEdge, and
 * keep things down to x = -(leftEdge + 40) in the buckets. The panel itself
 * (x < leftEdge, y < 480) is saved before the sprite passes and restored
 * after them, so sprites show only in the strip below it. */
extern "C" SLONG map_strip_dx, map_cull_left, map_os_xmin;
static UBYTE *panel_save;
static SLONG panel_save_size;

bool MapDisplay::StripSpritesBegin()
{
    bool on = !screen_is_classic() && leftEdge != 0
        && screen_height() > REFRESH_ROWS * BLOCK_SIZE;
    if (on && panel_save_size < leftEdge * REFRESH_ROWS * BLOCK_SIZE) {
        free(panel_save);
        panel_save_size = leftEdge * REFRESH_ROWS * BLOCK_SIZE;
        panel_save = (UBYTE *)malloc(panel_save_size);
        if (!panel_save) {
            panel_save_size = 0;
            on = false;
        }
    }
    map_strip_dx = on ? leftEdge : 0;
    map_cull_left = on ? -(leftEdge + 40) : -40;
    map_os_xmin = -map_strip_dx;   /* inlined IsOnScreen tests: x >= this in the strip */
    return on;
}

void MapDisplay::PanelSave()
{
    SLONG pitch = screen_pitch();
    for (SLONG y = 0; y < REFRESH_ROWS * BLOCK_SIZE; y++)
        memcpy(panel_save + y * leftEdge, lbDisplay.WScreen + y * pitch, leftEdge);
}

void MapDisplay::PanelRestore()
{
    SLONG pitch = screen_pitch();
    for (SLONG y = 0; y < REFRESH_ROWS * BLOCK_SIZE; y++)
        memcpy(lbDisplay.WScreen + y * pitch, panel_save + y * leftEdge, leftEdge);
}

void MapDisplay::ResetForPullOut()
{
// code at 0001:000561ec
}

/* draw_column / draw_delta_column: see the forwarders to the v1.1 code
 * near the top of this file (0x55f20 / 0x565b0). */

char unsigned MapDisplay::IsFullScreen()
{
// code at 0001:00016ac0
}

void MapDisplay::SetScrolled()
{
// code at 0001:00016a9c
}

void MapDisplay::SetCanSelectThing()
{
// code at 0001:00026020
}

void MapDisplay::ClearCanSelectThing()
{
// code at 0001:00025ffc
}

char unsigned MapDisplay::IsRegisteredRightClick()
{
// code at 0001:00025fc0
}

void MapDisplay::SetRegisteredRightClick()
{
// code at 0001:00025f9c
}

void MapDisplay::ClearRegisteredRightClick()
{
// code at 0001:00025f78
}

char unsigned MapDisplay::IsModified()
{
// code at 0001:00025f3c
}

void MapDisplay::ToggleGlassBuildings()
{
// code at 0001:00025f18
}

/* v1.1 0xc600: copies the whole map view from the b_screen torus to WScreen.
 * scroll is where the view starts in the torus, other the size of the part
 * before the wrap (other.x columns, other.y rows). */
void MapDisplay::FragCopyBScreenToWScreen()
{
    SLONG pitch = screen_pitch(), height = screen_height();
    SLONG left = leftEdge, sx = scroll.x, sy = scroll.y, ox = other.x, oy = other.y;
    UBYTE *w = lbDisplay.WScreen + left;
    UBYTE *b = b_screen;

    if (sx > left) {
        /* wrapped horizontally: each row is ox bytes from sx, then the
         * remaining sx - left bytes from the start of the torus */
        SLONG right = sx - left;
        SLONG parts = (sy != 0) ? 2 : 1;
        for (SLONG part = 0; part < parts; part++) {
            SLONG first = (sy == 0) ? 0 : (part == 0) ? sy : 0;
            SLONG rows = (sy == 0) ? height : (part == 0) ? oy : sy;
            for (SLONG i = 0; i < rows; i++, w += pitch) {
                const UBYTE *src = b + (first + i) * pitch;
                memcpy(w, src + sx, ox);
                memcpy(w + ox, src + left, right);
            }
        }
    } else if (sy != 0) {
        /* wrapped vertically only */
        if (left > 0) {
            copy_rows(w, b + sy * pitch + left, ox, oy, pitch);
            copy_rows(w + oy * pitch, b + left, ox, sy, pitch);
        } else {
            memcpy(lbDisplay.WScreen, b + sy * pitch, oy * pitch);
            memcpy(lbDisplay.WScreen + oy * pitch, b, sy * pitch);
        }
    } else {
        if (left > 0)
            copy_rows(w, b + left, ox, height, pitch);
        else
            memcpy(lbDisplay.WScreen, b, pitch * height);
    }
}

/** Counts a refresh_HR cell down, or clears it when the whole screen goes to
 * VRAM anyway (IFCBase::fullCopyToVRAM). */
static inline void refresh_cell_done(UBYTE *cell)
{
    if (IFCBase_fullCopyToVRAM)
        *cell = 0;
    else
        (*cell)--;
}

/** Copies the rows y0..y0+31 of a block run (view x xm, width w, at screen
 * x x0) from the b_screen torus to WScreen, split at the vertical wrap.
 * src_x is the torus x of the run's first byte, dst_dx its offset in the run. */
static void refresh_copy_run(SLONG y0, SLONG x0, SLONG src_x, SLONG dst_dx, SLONG width,
    SLONG scroll_y, SLONG wrap_y)
{
    SLONG pitch = screen_pitch();
    UBYTE *w = lbDisplay.WScreen;
    /* rows before the vertical wrap */
    if ((ULONG)wrap_y > (ULONG)y0) {
        ULONG n = (ULONG)(wrap_y - y0);
        if (n > BLOCK_SIZE)
            n = BLOCK_SIZE;
        copy_rows(w + y0 * pitch + x0 + dst_dx, b_screen + (scroll_y + y0) * pitch + src_x,
            width, (SLONG)n, pitch);
    }
    /* rows after it, from the top of the torus */
    if (wrap_y < y0 + BLOCK_SIZE) {
        SLONG r = y0 - wrap_y;
        SLONG n = r + BLOCK_SIZE;
        if (n > BLOCK_SIZE)
            n = BLOCK_SIZE;
        SLONG skip = BLOCK_SIZE - n;
        if (r < 0)
            r = 0;
        copy_rows(w + (y0 + skip) * pitch + x0 + dst_dx, b_screen + r * pitch + src_x,
            width, n, pitch);
    }
}

/* v1.1 0xcae0: copies the dirty blocks (refresh_HR) from b_screen to
 * WScreen, joining neighbouring blocks of a row into runs. The panel
 * columns are copied straight across; the map part comes from the torus. */
void MapDisplay::RefreshFromBScreen()
{
    if (!screen_is_classic()) {
        /* refresh_HR only covers 640 x 480: do its bookkeeping and copy
         * the whole map view; dirty panel cells are copied as in the
         * classic path (else tooltips drawn over the panel stay) */
        SLONG pitch = screen_pitch();
        for (SLONG row = 0; row < REFRESH_ROWS; row++)
            for (SLONG col = 0; col < REFRESH_COLS; col++)
                if (refresh_HR[row][col] != 0) {
                    refresh_cell_done(&refresh_HR[row][col]);
                    if (leftEdge != 0 && col < PANEL_COLS) {
                        SLONG off = row * BLOCK_SIZE * pitch + col * BLOCK_SIZE;
                        copy_rows(lbDisplay.WScreen + off, b_screen + off, BLOCK_SIZE, BLOCK_SIZE, pitch);
                    }
                }
        FragCopyBScreenToWScreen();
        return;
    }
    SLONG pitch = screen_pitch();
    SWORD wrap_x = (SWORD)(pitch - scroll.x);
    SWORD wrap_y = (SWORD)(screen_height() - scroll.y);

    for (SLONG row = 0; row < REFRESH_ROWS; row++) {
        SLONG y0 = row * BLOCK_SIZE;
        for (SLONG col = 0; col < REFRESH_COLS; col++) {
            UBYTE *cell = &refresh_HR[row][col];
            if (*cell == 0)
                continue;
            SLONG limit = (col < PANEL_COLS && leftEdge != 0) ? PANEL_COLS : REFRESH_COLS;
            SLONG end = col;
            for (;;) {
                refresh_cell_done(cell);
                cell++;
                end++;
                if (end >= limit || *cell == 0)
                    break;
            }
            SLONG x0 = col * BLOCK_SIZE;
            SLONG w = (end - col) * BLOCK_SIZE;
            col = end - 1;

            if (limit == PANEL_COLS) {
                copy_rows(lbDisplay.WScreen + y0 * pitch + x0, b_screen + y0 * pitch + x0,
                    w, BLOCK_SIZE, pitch);
                continue;
            }
            SLONG xm = x0 - (SLONG)leftEdge;   /* x within the map view */
            if (wrap_x > xm) {
                /* part before the horizontal wrap */
                SLONG wa = wrap_x - xm;
                if (wa > w)
                    wa = w;
                refresh_copy_run(y0, x0, scroll.x + xm, 0, wa, scroll.y, wrap_y);
            }
            if (xm + w > wrap_x) {
                /* part after it, from the left of the torus */
                SLONG bx = xm - wrap_x;
                SLONG wb = bx + w;
                if (wb > w)
                    wb = w;
                if (bx < 0)
                    bx = 0;
                refresh_copy_run(y0, x0, (SLONG)leftEdge + bx, w - wb, wb, scroll.y, wrap_y);
            }
        }
    }
}

BBOOL MapDisplay::IsOnScreen(SWORD arg1, SWORD arg2)
{
// code at 0001:0001d634
}

BBOOL MapDisplay::IsScrolling()
{
// code at 0001:0001d5f4
}

void MapDisplay::SetDrawFoundations()
{
// code at 0001:0001d5c8
}

void MapDisplay::ClearDrawFoundations()
{
// code at 0001:0001d59c
}

BBOOL MapDisplay::IsDrawFoundations()
{
// code at 0001:0001d560
}

BBOOL MapDisplay::IsGlassBuildings()
{
// code at 0001:00040614
}

BBOOL MapDisplay::IsExploredTerrainInView()
{
// code at 0001:0003923c
}

/*char unsigned MapDisplay::__defarg()
{
// code at 0001:0001d6ec
}*/

/*MyMinSprite * MapDisplay::__defarg()
{
// code at 0001:0001d6c8
}*/

/*MyMinSprite * MapDisplay::__defarg()
{
// code at 0001:0001d6a4
}*/

/******************************************************************************/

/* Entry points for the port's hooks (GW.EXE calls these with Watcom
 * register arguments through thunks). */
extern "C" void MapDisplay_DrawSingleColumn_hook(MapDisplay *md, UBYTE col, SBYTE kind)
{
    md->DrawSingleColumn(col, (MapRefreshColumn)kind);
}
extern "C" void MapDisplay_DrawRefreshColumns_hook(MapDisplay *md)
{
    md->DrawRefreshColumns();
}

extern "C" void MapDisplay_Draw_hook(MapDisplay *md)
{
    md->Draw();
}

extern "C" void MapDisplay_FragCopyBScreenToWScreen_hook(MapDisplay *md)
{
    md->FragCopyBScreenToWScreen();
}

extern "C" void MapDisplay_RefreshFromBScreen_hook(MapDisplay *md)
{
    md->RefreshFromBScreen();
}

extern "C" BBOOL MapDisplay_ScrollHandler_hook(MapDisplay *md)
{
    return md->ScrollHandler();
}

extern "C" void MapDisplay_DrawEdge_hook(MapDisplay *md, int which, int n)
{
    switch (which) {
    case 0: md->DrawTopRow((SWORD)n); break;
    case 1: md->DrawBottomRow((SWORD)n); break;
    case 2: md->DrawLeftColumn((UBYTE)n); break;
    case 3: md->DrawRightColumn((UBYTE)n); break;
    }
}

/* The game fills all 20 refreshColumns with memset in three places
 * (0x68523, 0x68721, 0x688d3); the port routes those calls here so the
 * columns past 20 get the same value. */
extern "C" void MapDisplay_FillRefreshColumns(UBYTE value)
{
    memset(extra_refresh_columns, value, sizeof(extra_refresh_columns));
}

extern "C" BBOOL MapDisplay_RegisterPoint_hook(MapDisplay *md, ULONG xy, SBYTE side)
{
    XY p;
    memcpy(&p, &xy, sizeof(p));
    return md->RegisterPoint(p, side);
}
