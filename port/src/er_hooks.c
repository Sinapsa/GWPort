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

void er_DrawSingleColumn(struct MapDisplay *md, uint32_t col, uint32_t kind)
{
    er_calls[ER_DRAW_SINGLE_COLUMN]++;
    MapDisplay_DrawSingleColumn_hook(md, (uint8_t)col, (int8_t)kind);
}

/* thunks from hookthunk.S */
extern char wct_er_DrawSingleColumn[];

void er_hooks_install(void)
{
    const char *off = getenv("GWPORT_NO_ER");
    if (off && *off && *off != '0')
        return;
    static const uint8_t dsc[] = {0x51, 0x56, 0x57, 0x55, 0x83, 0xec, 0x14};
    hook_jump(0x6c230, wct_er_DrawSingleColumn, dsc, sizeof dsc);
}
