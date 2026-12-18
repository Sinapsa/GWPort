/* Hooks that send game calls to functions rewritten in EngineRewrite.
 *
 * Each hooked offset is listed as "rewritten" in docs/gw_v11_symbols.md.
 * GWPORT_NO_ER=1 leaves the original code in place (to compare output).
 * er_calls counts the calls; GWPORT_FPS logs it with the frame rate. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "game.h"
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
uint8_t MapDisplay_RegisterPoint_hook(struct MapDisplay *md, uint32_t xy, int8_t side);
void MapDisplay_FillRefreshColumns(uint8_t value);
/* bio/src/map.cpp */
struct IsoMapBuffer;
void IsoMapBuffer_ProjectPixelOnWScreen_hook(struct IsoMapBuffer *iso, uint32_t xy, uint8_t colour);
extern int vid_map_redraw_pending;
void vid_watch_after_map(void);
void zoom_after_map(void);
void queue_map_lines(void);   /* queue.c */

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

static void er_selftest(struct MapDisplay *md);
void map_sprites_check(const void *md);   /* mapsprites.c */

void er_MapDraw(struct MapDisplay *md)
{
    er_calls[ER_MAP_DRAW]++;
    map_sprites_check(md);
    er_selftest(md);
    /* after a screen size change (vga.c): the game's own whole-map redraw,
     * as GWRecomp does (its 0x79D00), once the level is loaded */
    if (vid_map_redraw_pending) {
        vid_map_redraw_pending = 0;
        GAME_CALL(0x69d00, (uint32_t)(uintptr_t)md, 0, 0, 0);   /* MapDisplay::ForceRedraw */
    }
    MapDisplay_Draw_hook(md);
    queue_map_lines();
    zoom_after_map();
    vid_watch_after_map();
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
    uint32_t r = MapDisplay_ScrollHandler_hook(md);
    static int log_scroll = -1;
    if (log_scroll < 0) log_scroll = getenv("GWPORT_LOGSCROLL") != NULL;
    if (log_scroll && (r & 0xff) && D32(0x17668)) {   /* GWPORT_LOGSCROLL=1: each scroll step */
        const int16_t *m = (const int16_t *)(uintptr_t)D32(0x17668);
        const int16_t *win = (const int16_t *)md;
        gw_log("scroll: pointer %d,%d screen %dx%d win %d,%d", m[0], m[1], (int)D32(0x9ca78),
               (int)D32(0x9ca7c), win[0], win[1]);
    }
    return r;
}

/* the edge drawers: n is SWORD (rows) or UBYTE (columns) in dx/dl */
void er_DrawTopRow(struct MapDisplay *md, uint32_t n)      { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 0, (int16_t)n); }
void er_DrawBottomRow(struct MapDisplay *md, uint32_t n)   { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 1, (int16_t)n); }
void er_DrawLeftColumn(struct MapDisplay *md, uint32_t n)  { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 2, (uint8_t)n); }
void er_DrawRightColumn(struct MapDisplay *md, uint32_t n) { er_calls[ER_DRAW_EDGE]++; MapDisplay_DrawEdge_hook(md, 3, (uint8_t)n); }

uint32_t er_RegisterPoint(struct MapDisplay *md, uint32_t xy, uint32_t side)
{
    er_calls[ER_REGISTER_POINT]++;
    return MapDisplay_RegisterPoint_hook(md, xy, (int8_t)side);
}

/* IsoMapBuffer::ProjectPixelOnWScreen: radar dots, at the real screen pitch */
void er_RadarDot(struct IsoMapBuffer *iso, uint32_t xy, uint32_t colour)
{
    er_calls[ER_RADAR_DOT]++;
    IsoMapBuffer_ProjectPixelOnWScreen_hook(iso, xy, (uint8_t)colour);
}

/* The game's memset(md->refreshColumns, 2, 20) calls: same, plus the columns
 * past 20 that the rewrite keeps for wider screens. */
void *er_FillRefreshColumns(void *dst, uint32_t value, uint32_t len)
{
    memset(dst, (int)value, len);
    MapDisplay_FillRefreshColumns((uint8_t)value);
    return dst;
}

/* GWPORT_ER_SELFTEST=1: on the 100th map Draw, calls the original
 * RegisterPoint (kept callable by hook_wrap) and the rewrite on the same
 * random points and compares return value, refreshColumns and flags.
 * Points come mostly from screen pixels around the view (find_mapxy), with
 * leftEdge 0 and 128. Logs the mismatches and a summary. */
static void *orig_RegisterPoint;

static void er_selftest(struct MapDisplay *md)
{
    static unsigned draws;
    if (!orig_RegisterPoint || ++draws != 100)
        return;
    uint8_t *m = (uint8_t *)md;
    uint8_t save_cols[20], save_flags = m[0x1c];
    uint16_t save_left;
    memcpy(save_cols, m + 0x11bd, 20);
    memcpy(&save_left, m + 0x1d, 2);
    uint32_t seed = 12345;
    unsigned tests = 0, bad = 0, flagged = 0;
    for (int i = 0; i < 4000; i++) {
        seed = seed * 1103515245u + 12345u;
        uint32_t r = seed >> 8;
        uint16_t left = (i & 1) ? 128 : 0;
        int8_t side = (int8_t)((r % 3) - 1);
        int16_t mx, my;
        if (i % 8 == 7) {   /* anywhere on the map */
            mx = (int16_t)(r & 0x7fff);
            my = (int16_t)((r >> 3) & 0x7fff);
        } else {            /* a screen pixel near the view */
            int32_t sx = (int32_t)(r % 760) - 60, sy = (int32_t)((r >> 10) % 600) - 60;
            GAME_CALL(0x55c80, (uint32_t)(uintptr_t)&mx, (uint32_t)(uintptr_t)&my, (uint32_t)sx, (uint32_t)sy);
        }
        uint32_t xy = (uint16_t)mx | ((uint32_t)(uint16_t)my << 16);
        uint8_t start[20];
        for (int c = 0; c < 20; c++)
            start[c] = (uint8_t)((seed >> c) % 3);
        uint8_t start_flags = (uint8_t)(seed >> 3) & ~0x20;
        memcpy(m + 0x1d, &left, 2);

        memcpy(m + 0x11bd, start, 20); m[0x1c] = start_flags;
        uint8_t r1 = (uint8_t)wc_call(orig_RegisterPoint, (uint32_t)(uintptr_t)md, xy, (uint32_t)(int32_t)side, 0);
        uint8_t c1[20], f1 = m[0x1c];
        memcpy(c1, m + 0x11bd, 20);

        memcpy(m + 0x11bd, start, 20); m[0x1c] = start_flags;
        uint8_t r2 = MapDisplay_RegisterPoint_hook(md, xy, side);
        uint8_t c2[20], f2 = m[0x1c];
        memcpy(c2, m + 0x11bd, 20);

        tests++;
        flagged += r1 != 0;
        if (r1 != r2 || f1 != f2 || memcmp(c1, c2, 20) != 0) {
            if (++bad <= 10)
                gw_log("selftest RegisterPoint: xy %d,%d side %d left %u: ret %u/%u flags %02x/%02x cols %s",
                       mx, my, side, left, r1, r2, f1, f2, memcmp(c1, c2, 20) ? "differ" : "same");
        }
    }
    memcpy(m + 0x11bd, save_cols, 20);
    memcpy(m + 0x1d, &save_left, 2);
    m[0x1c] = save_flags;
    gw_log("selftest RegisterPoint: %u tests, %u flagged a column, %u mismatches", tests, flagged, bad);
}

/* thunks from hookthunk.S */
extern char wct_er_DrawSingleColumn[], wct_er_DrawRefreshColumns[], wct_er_MapDraw[],
    wct_er_FragCopy[], wct_er_RefreshFromBScreen[], wct_er_ScrollHandler[],
    wct_er_DrawTopRow[], wct_er_DrawBottomRow[], wct_er_DrawLeftColumn[], wct_er_DrawRightColumn[],
    wct_er_RegisterPoint[], wct_er_FillRefreshColumns[], wct_er_RadarDot[];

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

/* A* routes (ER bio/src/pathfind.cpp): the Physics slot (+0x94) of the
 * creature and specialist vtables goes to pathfind_physics, which runs the
 * original SmartMovingThing::Physics (0x49f60) with the route's corner as the
 * target. GWPORT_PATHFIND=v11 (launcher Options) starts with v1.1 movement;
 * the slot stays patched, pathfind_mode switches (net.c: the host's mode). */
extern int pathfind_mode;
void wct_pathfind_physics(void);
static void pathfind_install(void)
{
    const char *m = getenv("GWPORT_PATHFIND");
    if (m && (!_stricmp(m, "v11") || !strcmp(m, "0"))) pathfind_mode = 0;
    static const uint32_t vtables[] = {0x11d04, 0x12060};   /* Creature, PlSpec */
    for (unsigned i = 0; i < 2; i++) {
        uint32_t *slot = (uint32_t *)DPTR(vtables[i] + 0x94);
        if (*slot != (uint32_t)(uintptr_t)CODE(0x49f60))
            gw_fatal("pathfind: vtable 0x%x +0x94 is 0x%x, not Physics", vtables[i], *slot);
        *slot = (uint32_t)(uintptr_t)wct_pathfind_physics;
    }
    gw_log("pathfind: %s", pathfind_mode ? "A* routes" : "v1.1 movement");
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
    /* MapDisplay::RegisterPoint (66 callers) */
    static const uint8_t rp[] = {0x51, 0x56, 0x83, 0xec, 0x1c};
    const char *st = getenv("GWPORT_ER_SELFTEST");
    if (st && *st && *st != '0' && !er_skipped("RegisterPoint"))
        orig_RegisterPoint = hook_wrap(0x6a1c0, wct_er_RegisterPoint, sizeof rp, rp, sizeof rp);
    else
        hook_er("RegisterPoint", 0x6a1c0, wct_er_RegisterPoint, rp, sizeof rp);
    /* IsoMapBuffer::ProjectPixelOnWScreen (radar dots; the original uses a 640 pitch) */
    static const uint8_t dot[] = {0x51, 0x56, 0x83, 0xec, 0x04};
    hook_er("RadarDot", 0x6cd80, wct_er_RadarDot, dot, sizeof dot);
    /* memset(md->refreshColumns, 2, 20): SetPanelRefreshZones, CenterOn, ForceRedraw ... */
    if (!er_skipped("RefreshFill")) {
        static const uint32_t fills[] = {0x68523, 0x68721, 0x688d3, 0x69d17};
        for (unsigned i = 0; i < sizeof fills / sizeof fills[0]; i++)
            hook_call(fills[i], wct_er_FillRefreshColumns, 0x86c10);
    }
    pathfind_install();
}
