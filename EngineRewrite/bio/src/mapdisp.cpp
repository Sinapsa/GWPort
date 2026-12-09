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
#include <string.h>
#include "mapdisp.hpp"

#include "map.hpp"
#include "sndsample.hpp"
#include "data.hpp"
#include "bfscreen.h"
#include "drawsprr.h"
#include "poly.h"

/* Functions of GW.EXE v1.1 that are not rewritten yet; the port links these
 * names to the original code (docs/gw_v11_symbols.md). */
extern "C" {
void MapDisplay_draw_column(MapDisplay *md, SLONG col, SLONG y0, SLONG y1);
void MapDisplay_draw_delta_column(MapDisplay *md, SLONG col, SLONG y0, SLONG y1,
    SLONG *ymin, SLONG *ymax);
void MapDisplay_FragCopyBScreenToWScreen(MapDisplay *md);
void MapDisplay_RefreshFromBScreen(MapDisplay *md);
void MapDisplay_SelectAmbientSound(MapDisplay *md);
void MapDisplay_StaticSetZones(MapDisplay *md);
void MapDisplay_DrawMapSprites(MapDisplay *md);
/* find_mapxy() of bioeng, under a C name */
void gw_find_mapxy(SWORD *x, SWORD *y, SLONG sx, SLONG sy);
/* bio.grid: 128 x 128 GridTiles of 14 bytes (the BioGame layout in
 * EngineRewrite does not match v1.1 yet, so it is addressed directly) */
extern UBYTE gw_grid[];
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

/** Row width of the background buffer (b_screen); the map wraps around in it. */
#define BSCREEN_WRAP_WIDTH 640

/** Marks rows first_row..last_row of a refresh_HR column as needing a copy. */
static void mark_column_refresh(UBYTE col, SLONG first_row, SLONG last_row)
{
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

void MapDisplay::SetRefreshColumn(UBYTE arg1, MapRefreshColumn arg2)
{
// code at 0001:00056c30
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

void MapDisplay::DrawTopRow(SWORD arg1)
{
// code at 0001:00053d5a
}

void MapDisplay::DrawBottomRow(SWORD arg1)
{
// code at 0001:00053fbf
}

void MapDisplay::DrawLeftColumn(UBYTE arg1)
{
// code at 0001:00054353
}

void MapDisplay::DrawRightColumn(UBYTE arg1)
{
// code at 0001:0005457c
}

void MapDisplay::ForceRedraw()
{
// code at 0001:00054774
}

BBOOL MapDisplay::ScrollHandler()
{
// code at 0001:00054825
}

BBOOL MapDisplay::RegisterPoint(XY arg1, SBYTE arg2)
{
// code at 0001:00054c28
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
            screen = b_screen + row * BSCREEN_WRAP_WIDTH + (scroll.x - BSCREEN_WRAP_WIDTH);
            width = BSCREEN_WRAP_WIDTH;
        } else {
            screen = b_screen + row * BSCREEN_WRAP_WIDTH + (scroll.x - (SLONG)leftEdge);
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
    for (UBYTE col = (leftEdge == 0) ? 0 : 4; col < 20; col++) {
        if (refreshColumns[col] == RC_NODRAW)
            continue;
        DrawSingleColumn(col, refreshColumns[col]);
        refreshColumns[col] = RC_NODRAW;
    }
    setup_vecs(lbDisplay.WScreen, 0, 0, lbDisplay.GraphicsScreenWidth, lbDisplay.GraphicsScreenHeight);
}

/* v1.1 0x6c610: the per-frame map draw. */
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
    } else {
        RefreshFromBScreen();
        StaticSetZones();
    }

    /* map point under the pointer */
    gw_find_mapxy(&cursor.x, &cursor.y, gw_pointer_xy.x, gw_pointer_xy.y);
    ptrG = (GridTile *)(gw_grid + ((((cursor.y >> 8) & 0x7f) * GRID_SIZE)
        + ((cursor.x >> 8) & 0x7f)) * GRID_TILE_SIZE);

    DrawMapSprites();
    /* v1.1 then calls 0x54c90(0x1aa20), which has no effect (it only
     * counts a register down), so it is left out. */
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

void MapDisplay::FragCopyBScreenToWScreen()
{
    MapDisplay_FragCopyBScreenToWScreen(this);
}

void MapDisplay::RefreshFromBScreen()
{
    MapDisplay_RefreshFromBScreen(this);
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
