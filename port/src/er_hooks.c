/* Hooks that send game calls to functions rewritten in EngineRewrite.
 *
 * Each hooked offset is listed as "rewritten" in docs/gw_v11_symbols.md.
 * GWPORT_NO_ER=1 leaves the original code in place (to compare output).
 * er_calls counts the calls; GWPORT_FPS logs it with the frame rate. */
#include <stdint.h>
#include <stdlib.h>
#include "hook.h"

unsigned long er_calls[ER_HOOK_COUNT];

/* EngineRewrite entry points (bio/src/mapdisp.cpp) */
struct MapDisplay;
void MapDisplay_DrawSingleColumn_hook(struct MapDisplay *md, uint8_t col, int8_t kind);
void MapDisplay_DrawRefreshColumns_hook(struct MapDisplay *md);
void MapDisplay_Draw_hook(struct MapDisplay *md);
void MapDisplay_FragCopyBScreenToWScreen_hook(struct MapDisplay *md);
void MapDisplay_RefreshFromBScreen_hook(struct MapDisplay *md);

void er_DrawSingleColumn(struct MapDisplay *md, uint32_t col, uint32_t kind)
{
    er_calls[ER_DRAW_SINGLE_COLUMN]++;
    MapDisplay_DrawSingleColumn_hook(md, (uint8_t)col, (int8_t)kind);
}

void er_DrawRefreshColumns(struct MapDisplay *md)
{
    er_calls[ER_DRAW_REFRESH_COLUMNS]++;
    MapDisplay_DrawRefreshColumns_hook(md);
}

void er_MapDraw(struct MapDisplay *md)
{
    er_calls[ER_MAP_DRAW]++;
    MapDisplay_Draw_hook(md);
}

void er_FragCopy(struct MapDisplay *md)
{
    er_calls[ER_FRAG_COPY]++;
    MapDisplay_FragCopyBScreenToWScreen_hook(md);
}

void er_RefreshFromBScreen(struct MapDisplay *md)
{
    er_calls[ER_REFRESH_FROM_BSCREEN]++;
    MapDisplay_RefreshFromBScreen_hook(md);
}

/* thunks from hookthunk.S */
extern char wct_er_DrawSingleColumn[], wct_er_DrawRefreshColumns[], wct_er_MapDraw[],
    wct_er_FragCopy[], wct_er_RefreshFromBScreen[];

void er_hooks_install(void)
{
    const char *off = getenv("GWPORT_NO_ER");
    if (off && *off && *off != '0')
        return;
    static const uint8_t dsc[] = {0x51, 0x56, 0x57, 0x55, 0x83, 0xec, 0x14};
    hook_jump(0x6c230, wct_er_DrawSingleColumn, dsc, sizeof dsc);
    /* MapDisplay::DrawRefreshColumns and MapDisplay::Draw */
    static const uint8_t drc[] = {0x53, 0x51, 0x52, 0x56, 0x83, 0xec, 0x04};
    hook_jump(0x6c590, wct_er_DrawRefreshColumns, drc, sizeof drc);
    static const uint8_t draw[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x0c};
    hook_jump(0x6c610, wct_er_MapDraw, draw, sizeof draw);
    /* MapDisplay::FragCopyBScreenToWScreen and MapDisplay::RefreshFromBScreen */
    static const uint8_t frag[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x83, 0xec, 0x30};
    hook_jump(0xc600, wct_er_FragCopy, frag, sizeof frag);
    static const uint8_t rfb[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x83, 0xec, 0x5c};
    hook_jump(0xcae0, wct_er_RefreshFromBScreen, rfb, sizeof rfb);
}
