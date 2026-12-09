/* Hooks that send game calls to functions rewritten in EngineRewrite.
 *
 * Each hooked offset is listed as "rewritten" in docs/gw_v11_symbols.md.
 * GWPORT_NO_ER=1 leaves the original code in place (to compare output).
 * er_calls counts the calls; GWPORT_FPS logs it with the frame rate. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "hook.h"
#include "trap.h"

unsigned long er_calls[ER_HOOK_COUNT];

/* EngineRewrite entry points (bio/src/mapdisp.cpp) */
struct MapDisplay;
void MapDisplay_DrawSingleColumn_hook(struct MapDisplay *md, uint8_t col, int8_t kind);
void MapDisplay_DrawRefreshColumns_hook(struct MapDisplay *md);
void MapDisplay_Draw_hook(struct MapDisplay *md);
void MapDisplay_FragCopyBScreenToWScreen_hook(struct MapDisplay *md);
void MapDisplay_RefreshFromBScreen_hook(struct MapDisplay *md);
uint8_t MapDisplay_ScrollHandler_hook(struct MapDisplay *md);
void MapDisplay_DrawEdge_hook(struct MapDisplay *md, int which, int n);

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

uint32_t er_ScrollHandler(struct MapDisplay *md)
{
    er_calls[ER_SCROLL_HANDLER]++;
    return MapDisplay_ScrollHandler_hook(md);
}

/* the edge drawers: n is SWORD (rows) or UBYTE (columns) in dx/dl */
void er_DrawTopRow(struct MapDisplay *md, uint32_t n)      { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 0, (int16_t)n); }
void er_DrawBottomRow(struct MapDisplay *md, uint32_t n)   { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 1, (int16_t)n); }
void er_DrawLeftColumn(struct MapDisplay *md, uint32_t n)  { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 2, (uint8_t)n); }
void er_DrawRightColumn(struct MapDisplay *md, uint32_t n) { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 3, (uint8_t)n); }

/* thunks from hookthunk.S */
extern char wct_er_DrawSingleColumn[], wct_er_DrawRefreshColumns[], wct_er_MapDraw[],
    wct_er_FragCopy[], wct_er_RefreshFromBScreen[], wct_er_ScrollHandler[],
    wct_er_DrawTopRow[], wct_er_DrawBottomRow[], wct_er_DrawLeftColumn[], wct_er_DrawRightColumn[];

/* GWPORT_ER_SKIP=name,name,... leaves single functions original
 * (names as in the hook_er() calls below), for A/B comparisons. */
static int er_skipped(const char *name)
{
    const char *list = getenv("GWPORT_ER_SKIP");
    size_t n = strlen(name);
    while (list && *list) {
        if (strncmp(list, name, n) == 0 && (list[n] == ',' || list[n] == 0))
            return 1;
        list = strchr(list, ',');
        if (list) list++;
    }
    return 0;
}

static void hook_er(const char *name, uint32_t off, void *target, const uint8_t *expect, int len)
{
    if (er_skipped(name))
        gw_log("er: %s left original", name);
    else
        hook_jump(off, target, expect, len);
}

void er_hooks_install(void)
{
    const char *off = getenv("GWPORT_NO_ER");
    if (off && *off && *off != '0')
        return;
    static const uint8_t dsc[] = {0x51, 0x56, 0x57, 0x55, 0x83, 0xec, 0x14};
    hook_er("DrawSingleColumn", 0x6c230, wct_er_DrawSingleColumn, dsc, sizeof dsc);
    /* MapDisplay::DrawRefreshColumns and MapDisplay::Draw */
    static const uint8_t drc[] = {0x53, 0x51, 0x52, 0x56, 0x83, 0xec, 0x04};
    hook_er("DrawRefreshColumns", 0x6c590, wct_er_DrawRefreshColumns, drc, sizeof drc);
    static const uint8_t draw[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x0c};
    hook_er("Draw", 0x6c610, wct_er_MapDraw, draw, sizeof draw);
    /* MapDisplay::FragCopyBScreenToWScreen and MapDisplay::RefreshFromBScreen */
    static const uint8_t frag[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x83, 0xec, 0x30};
    hook_er("FragCopy", 0xc600, wct_er_FragCopy, frag, sizeof frag);
    static const uint8_t rfb[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55, 0x83, 0xec, 0x5c};
    hook_er("RefreshFromBScreen", 0xcae0, wct_er_RefreshFromBScreen, rfb, sizeof rfb);
    /* MapDisplay::ScrollHandler and the edge drawers it calls */
    static const uint8_t sh[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x2c};
    hook_er("ScrollHandler", 0x69dd0, wct_er_ScrollHandler, sh, sizeof sh);
    static const uint8_t top[] = {0x53, 0x51, 0x56, 0x57, 0x83, 0xec, 0x1c};
    hook_er("DrawTopRow", 0x69510, wct_er_DrawTopRow, top, sizeof top);
    static const uint8_t bottom[] = {0x53, 0x51, 0x56, 0x57, 0x83, 0xec, 0x20};
    hook_er("DrawBottomRow", 0x696f0, wct_er_DrawBottomRow, bottom, sizeof bottom);
    static const uint8_t left[] = {0x53, 0x51, 0x56, 0x57, 0x55, 0x83, 0xec, 0x10};
    hook_er("DrawLeftColumn", 0x699e0, wct_er_DrawLeftColumn, left, sizeof left);
    static const uint8_t right[] = {0x53, 0x51, 0x56, 0x57, 0x83, 0xec, 0x0c};
    hook_er("DrawRightColumn", 0x69b80, wct_er_DrawRightColumn, right, sizeof right);
}
