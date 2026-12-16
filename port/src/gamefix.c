/* Fixes for bugs of the original game (they happen in the DOS version too).
 *
 * A dying specialist of a computer player can stay alive for good (save
 * slot 4's enemy engineer, surrounded by the player's creatures).
 * PlSpec::Damage (0x2d220) puts a specialist whose strength runs out into
 * mode 4 (dying: mode +0x55 = 4, death animation from frame 0) and ignores
 * hits while the mode is 3 or 4; PlSpec::Update (0x34570) removes him when
 * the animation reaches its last frame. But the computer player's orders
 * (code 0x182f5..0x1971d, 0x24654) go through 0x66700, which clears bit
 * 0 of newMode (+0x57), aborts the special action (0x2f1c0) and sets
 * mode 1 without looking at the mode. Every 10 turns or so that took the
 * dying engineer out of mode 4; his Update then started a move, the next
 * hit killed him again and the death animation restarted from frame 0, so
 * it never reached its end. The wrapper ignores that order while the
 * specialist is dead or dying.
 *
 * A busy botanist cannot be given another plant. Picking a plant row in the
 * side panel and then the ground starts a planting zone (the map action's
 * placement, packet 0x10: handler 0x66750 aborts the old job and sets the
 * new one). While a job runs the game locks that: the list gadget (27,
 * flags at data 0x69f0) gets bit 0 in the panel setup (0xf660) and when
 * the job starts (0xfb10, from 0x5dd50), so a click on another plant does
 * nothing (only a ranger without a job is let through); and 0x1743c is 1
 * (0x5dd50 / 0x5dd90), so the map action (0x5d474) ignores the picked row
 * and a ground click is a plain move that cancels the job. Now the
 * botanist's plant list stays open, and a plant other than his current one,
 * picked while placement is armed, makes the next ground click a new zone;
 * a plain ground click still moves him as before, and a click on his own
 * (flashing) plant still does nothing.
 *
 * GWPORT_NO_FIX=1 leaves all fixes out. */
#include <stdint.h>
#include <stdlib.h>

#include "game.h"
#include "hook.h"
#include "trap.h"

#define PLS_TABLE 0x622d6   /* PlSpec entries, 200 bytes each */
#define PLS_SIZE  200
#define PLS_MODE  0x55

static void *orig_pls_order;

/* eax: unused here, edx: ThingIDX * (s16 index into the PlSpec table) */
uint32_t gamefix_pls_order(uint32_t a, uint32_t idx_ptr, uint32_t b, uint32_t c);
uint32_t gamefix_pls_order(uint32_t a, uint32_t idx_ptr, uint32_t b, uint32_t c)
{
    int16_t idx = *(int16_t *)(uintptr_t)idx_ptr;
    int8_t mode = (int8_t)D8(PLS_TABLE + idx * PLS_SIZE + PLS_MODE);
    if (mode == 3 || mode == 4)
        return a;
    return wc_call(orig_pls_order, a, idx_ptr, b, c);
}

/* The map action's "row picked and not busy" test (0x5d474: cmpb $0,
 * 0x1743c; jne 0x5d481), through gf_plant_busy_thunk (hookthunk.S): 0 =
 * idle (the picked row counts), else busy. act = the map action object
 * (esi): +0x14 = the side panel's list (+0 the specialist, +4 list mode,
 * 1 = plants, +9 + mode the picked row, +0xc + row the plant species,
 * +0x50 bit 0 = placement armed). */
#define BUSY_FLAG 0x1743c
uint32_t gf_plant_idle_ret, gf_plant_busy_ret;
static int rezone;   /* the test below let a new plant through; read by the next 0x2d8c9 */
static int plant_busy(uint32_t act)
{
    if (!D8(BUSY_FLAG)) return 0;
    uint8_t *list = (uint8_t *)(uintptr_t)*(uint32_t *)(uintptr_t)(act + 0x14);
    if (!list || list[4] != 1 || !(list[0x50] & 1)) return 1;
    int row = (int8_t)list[9 + 1];
    if (row < 0) return 1;
    uint8_t *pls = (uint8_t *)(uintptr_t)*(uint32_t *)list;
    if (!pls || pls[6] != 3 || !pls[0x82]) return 1;
    return list[0xc + row] == pls[0x83];   /* his own plant: as before */
}
int gamefix_plant_busy(uint32_t act);
int gamefix_plant_busy(uint32_t act)
{
    int r = plant_busy(act);
    rezone = !r && D8(BUSY_FLAG);
    return r;
}

/* The map action chooser 0x2d470, a botanist over bare ground with seeds
 * (0x2d8c9): action 6 (place a zone) unless he has a job (go +0x82) whose
 * submode (+0x7e) is 1 (planting). Through gf_rezone_thunk (eax = the
 * specialist): 0 = action 6 (0x2d8df), else none (0x2db45). A new plant
 * picked during the job (rezone, from the test above in the same map
 * action) gets action 6. */
uint32_t gf_rezone_ok_ret, gf_rezone_no_ret;
int gamefix_rezone(uint32_t pls);
int gamefix_rezone(uint32_t pls)
{
    uint8_t *p = (uint8_t *)(uintptr_t)pls;
    int ok = rezone;
    rezone = 0;
    if (!p[0x82] || ok) return 0;
    return (int8_t)p[0x7e] == 1;
}

/* Wrapped 0xf660 (panel list setup: eax = list, edx = specialist) and
 * 0xfb10 (job started: eax = list): afterwards, a botanist's plant list
 * (list mode +4 = 1) is not locked. */
#define LIST_GADGET_FLAGS 0x69f0
static void *orig_list_setup, *orig_list_busy;
static void plant_list_unlock(uint32_t list)
{
    uint8_t *l = (uint8_t *)(uintptr_t)list;
    uint8_t *pls = (uint8_t *)(uintptr_t)*(uint32_t *)l;
    if (l[4] != 1 || !pls || pls[6] != 3) return;
    uint8_t *spec = (uint8_t *)(uintptr_t)*(uint32_t *)(pls + 0xc0);
    if (spec && spec[0x16] == 1) D8(LIST_GADGET_FLAGS) &= (uint8_t)~1;
}
uint32_t gamefix_list_setup(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t gamefix_list_setup(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint32_t r = wc_call(orig_list_setup, a, d, b, c);
    plant_list_unlock(a);
    return r;
}
uint32_t gamefix_list_busy(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t gamefix_list_busy(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint32_t r = wc_call(orig_list_busy, a, d, b, c);
    plant_list_unlock(a);
    return r;
}

/* The list click handler's toggle (0xffd8: a click on the picked row
 * unpicks it), through gf_ownrow_thunk (esi = the list): with the list
 * open on a busy botanist, a click on his own (flashing) plant does
 * nothing, as when the list was locked (leaves by 0x10204). */
uint32_t gf_ownrow_back, gf_ownrow_skip;
uint32_t gf_level_byte, gf_level_back, gf_techup_back;   /* hookthunk.S level thunks */

/* an `incb/decb disp32(%eax)` (fe 80 / fe 88) at code offset off */
static void check_incdec(uint32_t off, uint8_t modrm, uint32_t disp)
{
    const uint8_t *c = (const uint8_t *)(uintptr_t)(g_code_base + off);
    if (c[0] != 0xfe || c[1] != modrm || *(const uint32_t *)(c + 2) != disp)
        gw_fatal("gamefix: code at 0x%x differs - wrong GW.EXE version?", (unsigned)off);
}
int gamefix_own_row(uint32_t list);
int gamefix_own_row(uint32_t list)
{
    uint8_t *l = (uint8_t *)(uintptr_t)list;
    uint8_t *pls = (uint8_t *)(uintptr_t)*(uint32_t *)l;
    if (l[4] != 1 || !D8(BUSY_FLAG) || !pls || pls[6] != 3 || !pls[0x82]) return 0;
    uint8_t *spec = (uint8_t *)(uintptr_t)*(uint32_t *)(pls + 0xc0);
    return spec && spec[0x16] == 1;
}

/* TopoMorpher (data 0x198ef: 25 TopoGrids of 176 bytes, the terrain morphs
 * of craters and flattening; timer +0xc = -1 when free) keeps their count
 * in a byte at +0x1130 (data 0x1aa1f). The job aborts (0x2f227, 0x3083c)
 * and AbortTopoGrid (0x35aa0) free a grid and count it down without
 * checking that it was still running: one that had already finished (its
 * update, 0x53baa, counted it down) is counted twice. The byte wraps to
 * 255; Create then refuses every new grid, and the update (0x53b60) walks
 * that many records - past the 25, through the map grid (data 0x1af86),
 * whose bytes it takes for running morphs: the heights are rewritten
 * every turn into spikes, and the game slows down (a user's save, slot 3,
 * count 215). Wrapped 0x53b60 (eax = the morpher): recount the running
 * grids first. That also stops it in a save that already has it. */
#define TOPO_COUNT 25
#define TOPO_SIZE 176
static void *orig_topo_update;
uint32_t gamefix_topo_update(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t gamefix_topo_update(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    uint8_t *m = (uint8_t *)(uintptr_t)a;
    int n = 0;
    for (int i = 0; i < TOPO_COUNT; i++) n += *(int16_t *)(m + TOPO_SIZE * i + 0xc) != -1;
    if (m[0x1130] != n) {
        static int told;
        if (told++ < 5) gw_log("gamefix: terrain morph count was %d, %d running", m[0x1130], n);
        m[0x1130] = (uint8_t)n;
    }
    return wc_call(orig_topo_update, a, d, b, c);
}

void gamefix_install(void);
void gamefix_install(void)
{
    const char *off = getenv("GWPORT_NO_FIX");
    if (off && *off && *off != '0')
        return;
    extern char wct_gamefix_pls_order[];
    /* push ebx; movswl (edx), ebx; lea 0(,ebx,4), eax */
    static const uint8_t po[] = {0x53, 0x0f, 0xbf, 0x1a, 0x8d, 0x04, 0x9d, 0x00, 0x00, 0x00, 0x00};
    orig_pls_order = hook_wrap(0x66700, wct_gamefix_pls_order, sizeof po, po, sizeof po);

    /* cmpb $0, 0x1743c (address relocated); jne +4 */
    uint8_t *c = (uint8_t *)(uintptr_t)(g_code_base + 0x5d474);
    if (c[0] != 0x80 || c[1] != 0x3d || c[2] + (c[3] << 8) + (c[4] << 16) + ((uint32_t)c[5] << 24) != g_data_base + BUSY_FLAG ||
        c[6] != 0 || c[7] != 0x75 || c[8] != 0x04)
        gw_fatal("gamefix: code at 0x5d474 differs - wrong GW.EXE version?");
    extern char gf_plant_busy_thunk[];
    gf_plant_idle_ret = g_code_base + 0x5d47d;
    gf_plant_busy_ret = g_code_base + 0x5d481;
    hook_jump(0x5d474, gf_plant_busy_thunk, NULL, 0);
    /* cmpb $0, 0x82(%eax); je +0x0d; movsbl 0x7e(%eax), %eax; cmp $1, %eax; je 0x2db45 */
    static const uint8_t rz[] = {0x80, 0xb8, 0x82, 0x00, 0x00, 0x00, 0x00, 0x74, 0x0d, 0x0f, 0xbe, 0x40, 0x7e,
                                 0x83, 0xf8, 0x01, 0x0f, 0x84};
    extern char gf_rezone_thunk[];
    gf_rezone_ok_ret = g_code_base + 0x2d8df;
    gf_rezone_no_ret = g_code_base + 0x2db45;
    hook_jump(0x2d8c9, gf_rezone_thunk, rz, sizeof rz);
    static const uint8_t orow[] = {0xb8, 0xff, 0xff, 0xff, 0xff, 0x88, 0xc6};   /* mov $-1, eax; mov al, dh */
    extern char gf_ownrow_thunk[];
    gf_ownrow_back = g_code_base + 0xffdd;
    gf_ownrow_skip = g_code_base + 0x10204;
    hook_jump(0xffd8, gf_ownrow_thunk, orow, sizeof orow);
    extern char wct_gamefix_list_setup[], wct_gamefix_list_busy[];
    static const uint8_t ls[] = {0x53, 0x51, 0x56, 0x57, 0x55};   /* push ebx, ecx, esi, edi, ebp */
    static const uint8_t lb[] = {0x53, 0x51, 0x52, 0x8b, 0x10};   /* push ebx, ecx, edx; mov (eax), edx */
    orig_list_setup = hook_wrap(0xf660, wct_gamefix_list_setup, sizeof ls, ls, sizeof ls);
    orig_list_busy = hook_wrap(0xfb10, wct_gamefix_list_busy, sizeof lb, lb, sizeof lb);
    extern char wct_gamefix_topo_update[];
    static const uint8_t tu[] = {0x53, 0x51, 0x52, 0x83, 0xec, 0x04};   /* push ebx, ecx, edx; sub $4, esp */
    orig_topo_update = hook_wrap(0x53b60, wct_gamefix_topo_update, sizeof tu, tu, sizeof tu);

    /* the level byte (player +0x6e7) past the campaign's 25 levels: no
     * LEVELS\hdrco header ("Planet Invalid"), no data\levscr06, wrong
     * terrain. The cheat raised it without a limit. */
    extern char gf_levup_thunk[], gf_levdown_thunk[], gf_techup_thunk[];
    gf_level_byte = g_data_base + 0x18123;
    gf_level_back = g_code_base + 0x7a7a;
    gf_techup_back = g_code_base + 0x66c32;
    check_incdec(0x7a74, 0x80, gf_level_byte);
    check_incdec(0x7a5f, 0x88, gf_level_byte);
    check_incdec(0x66c2c, 0x80, 0x6e7);
    hook_jump(0x7a74, gf_levup_thunk, NULL, 0);
    hook_jump(0x7a5f, gf_levdown_thunk, NULL, 0);
    hook_jump(0x66c2c, gf_techup_thunk, NULL, 0);
}
