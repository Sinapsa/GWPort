/* Building shortcuts (GOALS "Building shortcuts and creature controls").
 *
 * With one of your engineers selected and his building list open in the
 * side panel, a letter picks a building from that list, as a click on its
 * row would: the list scrolls so the row is in view, the building's help
 * text and sound come, and placement is armed (the building follows the
 * pointer). An engineer builds only the first stage of each building; the
 * later stages are upgrades of a building that stands (an action on it),
 * so they have no keys.
 *
 *   E Extractor               F First Stage Distributor
 *   X Photon Processor        G Gene Pod
 *   R Recycling Plant         V GOOP Vat
 *   U Pulper                  L Landing Pad
 *   H Tech Facility           C Ethereal Detector
 *   O Rotator                 B Fusion Battery
 *   I Shield Generator        N Stunner Turret
 *
 * P stays the game's pause key, W A S D the scrolling. While the v1.1 cheat
 * mode (SALMONAXE) is on, the letters are its keys and do nothing here.
 * Not with Ctrl or Alt.
 *
 * The side panel's order list is data 0x8595f (gw_v11_symbols.md): +0
 * PlSpec, +4 mode (0 buildings), +6 + mode the first row shown (4 rows),
 * +9 + mode the picked row, +0xc + i the row's building family (0..13, the
 * help topics of its three stages at data 0x4a7c + 3 * family), +0x2c + i
 * disabled, +0x4c count, +0x4e slide (10 = open). Its gadget handler
 * 0xfd40 (eax = list, edx = event) takes event 0x15 as a click on the row
 * under the pointer y (data 0x9f4a4, GUI rows: (y - 216) / 32 + first
 * row); the key sets that y for the call and puts it back, so the pointer
 * does not move.
 *
 * In the modern controls the help box of each building (the ? button, then
 * a click on the building or its row) ends with its key: the text pointer
 * of the family's first-stage topic (data 0x4a7c + 3 * family; title and
 * text pointers at 0x15148 + 8 (topic - 1), filled when the texts load) is
 * pointed at a copy with "SHORTCUT KEY: E" added. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "game.h"
#include "trap.h"
#include "hook.h"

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

/* building families (the list's items): 0 Gene Pod, 1 Stunner Turret,
 * 2 Pulper, 3 First Stage Distributor, 4 Recycling Plant, 5 Landing Pad,
 * 6 Photon Processor, 7 Ethereal Detector, 8 Rotator, 9 Fusion Battery,
 * 10 Tech Facility, 11 Extractor, 12 Shield Generator, 13 GOOP Vat */
static const struct { SDL_Scancode sc; uint8_t family; } keys[] = {
    {SDL_SCANCODE_E, 11}, {SDL_SCANCODE_F, 3},  {SDL_SCANCODE_X, 6},  {SDL_SCANCODE_G, 0},
    {SDL_SCANCODE_R, 4},  {SDL_SCANCODE_V, 13}, {SDL_SCANCODE_U, 2},  {SDL_SCANCODE_L, 5},
    {SDL_SCANCODE_H, 10}, {SDL_SCANCODE_C, 7},  {SDL_SCANCODE_O, 8},  {SDL_SCANCODE_B, 9},
    {SDL_SCANCODE_I, 12}, {SDL_SCANCODE_N, 1},
};
#define NKEYS ((int)(sizeof keys / sizeof keys[0]))

static int pending = -1;   /* the key's index, run at the next poll */
static int pending_cancel; /* unpick the armed building at the next poll */
int buildkeys_unpicking;   /* gamefix.c: this row click unpicks, Shift or not */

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

/* the selected specialist's side panel list (any mode: 0 buildings, 1
 * plants, 2 ranger orders) with a row armed (picked, +0x50 bit 0): the
 * next left click on the map places it */
static uint8_t *armed_list(void)
{
    if (D32(CURRENT_IFC) != g_data_base + IFC_LEVEL || D32(PENDING_IFC)) return NULL;
    uint8_t *l = (uint8_t *)DPTR(ORDER_LIST);
    uint32_t pls = *(uint32_t *)l;
    if (!pls || pls != D32(SELECTED) || l[4] > 2) return NULL;
    const uint8_t *p = (const uint8_t *)(uintptr_t)pls;
    if (p[6] != 3 || p[24] != D8(CUR_PLAYER)) return NULL;
    if ((int8_t)l[0x4e] != 10 || D8(LIST_GADGET_F) & 1) return NULL;
    if ((int8_t)l[9 + l[4]] < 0 || !(l[0x50] & 1)) return NULL;
    return l;
}

/* The gene buildings (Gene Pod / Machine / Lab): the side panel's LabPad
 * (data 0x859d6; GWRecomp labpad.hpp: +4 the building, +8 makeStatus, +0x62
 * listPosition; a Watcom virtual base: the vbtable at +0 gives +0x8d, the
 * MainInterfacePad part, whose vtable is at +6) is the current pad when
 * data 0x859bc points at that part. LabPad::Update (0x58380, eax = the pad,
 * dx = the gadget) handles gadget 8, the red make button, and 9 / 10, the
 * list's left / right arrows; each acts on a click's release (the mouse
 * state at data 0x9f49c: bit 0x8; 0x8001 = held), and the make button only
 * after a hover (no bits) has set makeStatus to 2. Space makes the creature
 * shown, the mouse wheel over the panel turns the list: queued, and run
 * inside the game's next LabPad::Update call (wrapped) with the mouse state
 * set for it and put back. */
#define LABPAD        0x859d6
#define LABPAD_BASE   (LABPAD + 0x8d)
#define CUR_PAD       0x859bc
#define MOUSE_STATE   0x9f49c
#define LABPAD_UPDATE 0x58380
#define LAB_MAKE      8
#define LAB_LEFT      9
#define LAB_RIGHT     10

static int lab_pending;   /* gadget to press in the pad's next update; 0 none */

static int lab_shown(void)
{
    return D32(CURRENT_IFC) == g_data_base + IFC_LEVEL && !D32(PENDING_IFC)
        && D32(CUR_PAD) == g_data_base + LABPAD_BASE;
}

static void *orig_labupd;   /* LabPad::Update, wrapped (buildkeys_labupd) */

/* inside the game's own LabPad::Update call: the gadget's hover (the make
 * button arms on it) and release; returns the last call's result */
static uint32_t lab_press(uint32_t pad, int id, uint32_t b, uint32_t c)
{
    uint16_t keep = D16(MOUSE_STATE);
    if (id == LAB_MAKE) {
        D16(MOUSE_STATE) = 0;
        wc_call(orig_labupd, pad, (uint32_t)id, b, c);
    }
    D16(MOUSE_STATE) = 8;
    uint32_t r = wc_call(orig_labupd, pad, (uint32_t)id, b, c);
    D16(MOUSE_STATE) = keep;
    return r;
}

/* LabPad::Update (0x58380), every turn while the pad is shown: a queued
 * press runs here, in the game's own update, so the packet the make button
 * writes (*0x157f4: type 0xc, the species and the building) goes out with
 * the turn. From the input poll it was overwritten before it was sent. */
uint32_t buildkeys_labupd(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t buildkeys_labupd(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    int queue_lab_press(uint32_t pad);   /* queue.c: 1 = the press is the queue's */
    if (lab_pending && a == g_data_base + LABPAD) {
        int id = lab_pending;
        lab_pending = 0;
        if (id == LAB_MAKE && queue_lab_press(a)) return wc_call(orig_labupd, a, d, b, c);
        return lab_press(a, id, b, c);
    }
    uint16_t ms = D16(MOUSE_STATE);
    if (a == g_data_base + LABPAD && (int16_t)d == LAB_MAKE && (ms & 8) && !(ms & 0x8001)
        && queue_lab_press(a)) {
        D16(MOUSE_STATE) = 0;   /* the release does nothing more: a hover */
        uint32_t r = wc_call(orig_labupd, a, d, b, c);
        D16(MOUSE_STATE) = ms;
        return r;
    }
    return wc_call(orig_labupd, a, d, b, c);
}

/* zoom.c: the wheel over the panel; 1 = taken */
int buildkeys_wheel(float dy);
int buildkeys_wheel(float dy)
{
    if (!lab_shown()) return 0;
    lab_pending = dy > 0 ? LAB_LEFT : LAB_RIGHT;
    return 1;
}

/* the key hook (hotkeys.c): 1 = the key was taken */
int buildkeys_key(int sc, int down);
int buildkeys_key(int sc, int down)
{
    if (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT)) return 0;
    if (sc == SDL_SCANCODE_SPACE && lab_shown()) {
        if (down) lab_pending = LAB_MAKE;
        return 1;
    }
    for (int k = 0; k < NKEYS; k++)
        if ((int)keys[k].sc == sc) {
            if (!open_list()) return 0;
            if (down) pending = k;
            return 1;
        }
    return 0;
}

#define FAMILY_TOPICS 0x4a7c
#define HELP_TEXTS    0x15148

/* the modern controls' help texts with the keys (see the top) */
static void help_keys(void)
{
    static int modern = -1;
    static char *mine[NKEYS];
    if (modern < 0) {
        const char *e = getenv("GWPORT_CONTROLS");
        modern = e && !_stricmp(e, "modern");
    }
    if (!modern) return;
    for (int k = 0; k < NKEYS; k++) {
        int topic = D8(FAMILY_TOPICS + 3 * (uint32_t)keys[k].family);
        if (!topic) continue;
        uint32_t *tp = (uint32_t *)DPTR(HELP_TEXTS + 8 * (uint32_t)(topic - 1) + 4);
        const char *t = (const char *)(uintptr_t)*tp;
        if (!t || t == mine[k]) continue;   /* not loaded yet, or done */
        size_t n = strlen(t) + 40;
        char *c = realloc(mine[k], n);
        if (!c) continue;
        snprintf(c, n, "%s\n\nSHORTCUT KEY: %s", t, SDL_GetScancodeName(keys[k].sc));
        mine[k] = c;
        *tp = (uint32_t)(uintptr_t)c;
        gw_log("buildkeys: help topic %d (%s) +key %s, %u chars", topic,
               (const char *)(uintptr_t)D32(HELP_TEXTS + 8 * (uint32_t)(topic - 1)),
               SDL_GetScancodeName(keys[k].sc), (unsigned)strlen(c));
    }
}

/* the game's click on list row ROW (scrolled into view first): picks it,
 * or unpicks it when it is the picked row */
static void click_row(uint8_t *l, int row)
{
    int cnt = l[0x4c];
    int top = l[6 + l[4]];   /* each mode keeps its own top row (0xff10..) */
    if (row < top) top = row;
    if (row >= top + ROWS_SHOWN) top = row - ROWS_SHOWN + 1;
    if (top > cnt - ROWS_SHOWN) top = cnt - ROWS_SHOWN;
    if (top < 0) top = 0;
    l[6 + l[4]] = (uint8_t)top;
    int16_t keep = (int16_t)D16(POINTER_Y);
    D16(POINTER_Y) = (uint16_t)(LIST_TOP + ROW_H * (row - top) + ROW_H / 2);
    GAME_CALL(LIST_HANDLER, (uint32_t)(uintptr_t)l, EV_ROW_CLICK, 0, 0);
    D16(POINTER_Y) = (uint16_t)keep;
}

/* the modern controls' right click while a building, a plant or a ranger
 * order is armed (input.c): 1 = taken, the row is unpicked at the next poll
 * (the specialist stays selected) */
int buildkeys_cancel(void);
int buildkeys_cancel(void)
{
    if (!armed_list()) return 0;
    pending_cancel = 1;
    return 1;
}

/* input.c: a row is armed, so a left click on the map places it */
int buildkeys_armed(void);
int buildkeys_armed(void)
{
    return armed_list() != NULL;
}

/* debug commands (debugcmd.c, on the game's thread) */
/* `lab make|left|right|N`: press a LabPad gadget in its next update; 0 =
 * no gene pad shown */
int buildkeys_lab(int id);
int buildkeys_lab(int id)
{
    if (!lab_shown()) return 0;
    lab_pending = id;
    return 1;
}

/* `panel click N`: the game's click on row N of the selected specialist's
 * open list, any mode (buildings, plants, ranger orders; as a click on it:
 * picks it, or unpicks the picked row); 0 = no list open */
int buildkeys_row(int row);
int buildkeys_row(int row)
{
    uint8_t *l = (uint8_t *)DPTR(ORDER_LIST);
    uint32_t pls = *(uint32_t *)l;
    if (D32(CURRENT_IFC) != g_data_base + IFC_LEVEL || D32(PENDING_IFC)) return 0;
    if (!pls || pls != D32(SELECTED) || l[4] > 2 || (int8_t)l[0x4e] != 10 || D8(LIST_GADGET_F) & 1) return 0;
    if (!l || row < 0 || row >= l[0x4c]) return 0;
    click_row(l, row);
    return 1;
}

/* every input poll, on the game's thread */
void buildkeys_poll(void);
void buildkeys_poll(void)
{
    void queue_poll(void);   /* queue.c: the building list unlocked while Shift is held */
    help_keys();
    queue_poll();
    if (lab_pending && !lab_shown()) lab_pending = 0;
    if (pending_cancel) {
        pending_cancel = 0;
        uint8_t *l = armed_list();
        if (l) {
            buildkeys_unpicking = 1;
            click_row(l, (int8_t)l[9 + l[4]]);
            buildkeys_unpicking = 0;
        }
    }
    int k = pending;
    pending = -1;
    if (k < 0) return;
    uint8_t *l = open_list();
    if (!l) return;
    int cnt = l[0x4c], row = -1;
    for (int i = 0; i < cnt; i++)
        if (l[0xc + i] == keys[k].family) { row = i; break; }
    if (row < 0) return;   /* not (yet) in this engineer's list */
    l[9] = 0xff;   /* a click on the picked row would unpick it */
    click_row(l, row);
}


/* hook.c */
void buildkeys_install(void);
void buildkeys_install(void)
{
    extern char wct_buildkeys_labupd[];
    static const uint8_t pro[] = {0x53, 0x51, 0x56, 0x57, 0x55, 0x89, 0xe5};
    orig_labupd = hook_wrap(0x58380, wct_buildkeys_labupd, sizeof pro, pro, sizeof pro);
}
