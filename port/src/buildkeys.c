/* Building shortcuts (GOALS "Building shortcuts and creature controls").
 *
 * With one of your engineers selected and his building list open in the
 * side panel, a letter picks a building from that list, as a click on its
 * row would: the list scrolls so the row is in view, the building's help
 * text and sound come, and placement is armed (the building follows the
 * pointer). A key stands for a group of buildings (the list shows each at
 * the level it has reached, e.g. Third Stage Distributor for F); pressing
 * it again goes on to the next building of the group in the list.
 *
 *   E Extractor               F Distributors (1st / 2nd / 3rd stage)
 *   P Photon Processor, Spectral Sponge, EM Trap
 *   G Genepod, Gene Machine, Gene Lab
 *   R Recycling Plant, Recyclotron, Goop Factory
 *   V GOOP Vat                U Pulper, Pulveriser, Mass Pulveriser
 *   L Landing Pad             H Tech Facility
 *   C Ethereal Detector, Scope, Observatory
 *   O Rotator, Wind Processor, Atmospheric Generator
 *   B Fusion Battery, Fusion Generator
 *   I Shield Generator, Sanctuary Generator, Denial Dome
 *   N Stunner, Zap, Blaster Turret
 *
 * W A S D are left to the scrolling. While the v1.1 cheat mode (SALMONAXE)
 * is on, the letters are its keys and do nothing here. Not with Ctrl or Alt.
 *
 * The side panel's order list is data 0x8595f (gw_v11_symbols.md): +0
 * PlSpec, +4 mode (0 buildings), +6 + mode the first row shown (4 rows),
 * +9 + mode the picked row, +0xc + i the building type, +0x2c + i disabled,
 * +0x4c count, +0x4e slide (10 = open). Its gadget handler 0xfd40 (eax =
 * list, edx = event) takes event 0x15 as a click on the row under the
 * pointer y (data 0x9f4a4, GUI rows: (y - 216) / 32 + first row); the key
 * sets that y for the call and puts it back, so the pointer does not move. */
#include <stdint.h>
#include <SDL3/SDL.h>

#include "game.h"

#define ORDER_LIST    0x8595f
#define LIST_GADGET_F 0x69f0     /* bit 0: the list is locked (busy specialist) */
#define POINTER_Y     0x9f4a4    /* s16, GUI coordinates */
#define SELECTED      0x17434    /* Thing* */
#define CUR_PLAYER    0x17431
#define RUN_FLAGS_1   0x17661
#define CHEAT_BIT     0x10
#define CURRENT_IFC   0x157e8
#define PENDING_IFC   0x157ec
#define IFC_LEVEL     0x85e9a
#define LIST_HANDLER  0xfd40
#define EV_ROW_CLICK  0x15
#define LIST_TOP      216
#define ROW_H         32
#define ROWS_SHOWN    4

static const struct { SDL_Scancode sc; uint8_t types[4]; } keys[] = {
    {SDL_SCANCODE_E, {33, 0xff}},
    {SDL_SCANCODE_F, {9, 10, 11, 0xff}},
    {SDL_SCANCODE_P, {18, 19, 20, 0xff}},
    {SDL_SCANCODE_G, {0, 1, 2, 0xff}},
    {SDL_SCANCODE_R, {12, 13, 14, 0xff}},
    {SDL_SCANCODE_V, {39, 0xff}},
    {SDL_SCANCODE_U, {6, 7, 8, 0xff}},
    {SDL_SCANCODE_L, {15, 0xff}},
    {SDL_SCANCODE_H, {30, 0xff}},
    {SDL_SCANCODE_C, {21, 22, 23, 0xff}},
    {SDL_SCANCODE_O, {24, 25, 26, 0xff}},
    {SDL_SCANCODE_B, {27, 28, 0xff}},
    {SDL_SCANCODE_I, {36, 37, 38, 0xff}},
    {SDL_SCANCODE_N, {3, 4, 5, 0xff}},
};
#define NKEYS ((int)(sizeof keys / sizeof keys[0]))

static int pending = -1;   /* the key's index, run at the next poll */

static int in_group(int k, int type)
{
    for (int j = 0; j < 4 && keys[k].types[j] != 0xff; j++)
        if (keys[k].types[j] == type) return 1;
    return 0;
}

/* the engineer's building list is open and takes clicks */
static uint8_t *open_list(void)
{
    if (D32(CURRENT_IFC) != g_data_base + IFC_LEVEL || D32(PENDING_IFC)) return NULL;
    if (D8(RUN_FLAGS_1) & CHEAT_BIT) return NULL;
    uint8_t *l = (uint8_t *)DPTR(ORDER_LIST);
    uint32_t pls = *(uint32_t *)l;
    if (!pls || pls != D32(SELECTED) || l[4] != 0) return NULL;
    const uint8_t *p = (const uint8_t *)(uintptr_t)pls;
    if (p[6] != 3 || p[24] != D8(CUR_PLAYER)) return NULL;   /* a PlSpec of yours */
    if ((int8_t)l[0x4e] != 10 || D8(LIST_GADGET_F) & 1) return NULL;
    return l;
}

/* the key hook (hotkeys.c): 1 = the key was taken */
int buildkeys_key(int sc, int down);
int buildkeys_key(int sc, int down)
{
    if (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) return 0;
    for (int k = 0; k < NKEYS; k++)
        if ((int)keys[k].sc == sc) {
            if (!open_list()) return 0;
            if (down) pending = k;
            return 1;
        }
    return 0;
}

/* every input poll, on the game's thread */
void buildkeys_poll(void);
void buildkeys_poll(void)
{
    int k = pending;
    pending = -1;
    if (k < 0) return;
    uint8_t *l = open_list();
    if (!l) return;
    int cnt = l[0x4c], picked = (int8_t)l[9];
    /* the next row of the group after the picked one (wrapping), an
     * enabled one first; a disabled one gets the game's refusal sound */
    int row = -1, first_any = -1;
    for (int n = 1; n <= cnt; n++) {
        int i = ((picked >= 0 && in_group(k, l[0xc + picked]) ? picked : -1) + n + cnt) % cnt;
        if (!in_group(k, l[0xc + i])) continue;
        if (first_any < 0) first_any = i;
        if (!l[0x2c + i]) { row = i; break; }
    }
    if (row < 0) row = first_any;
    if (row < 0) return;   /* not in this engineer's list */
    int top = l[6];
    if (row < top) top = row;
    if (row >= top + ROWS_SHOWN) top = row - ROWS_SHOWN + 1;
    if (top > cnt - ROWS_SHOWN) top = cnt - ROWS_SHOWN;
    if (top < 0) top = 0;
    l[6] = (uint8_t)top;
    l[9] = 0xff;   /* a click on the picked row would unpick it */
    int16_t keep = (int16_t)D16(POINTER_Y);
    D16(POINTER_Y) = (uint16_t)(LIST_TOP + ROW_H * (row - top) + ROW_H / 2);
    GAME_CALL(LIST_HANDLER, (uint32_t)(uintptr_t)l, EV_ROW_CLICK, 0, 0);
    D16(POINTER_Y) = (uint16_t)keep;
}
