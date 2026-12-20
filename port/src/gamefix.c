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
 * A plant dragged through a shield bounces. The shield's scan (0x27480,
 * ShieldScan) looks at every thing crossing a shield's edge: your own or
 * an ally's creatures and specialists pass (LASDOWN2.WAV), an enemy's are
 * pushed back (0x271e0, LASHIELD.WAV) and damaged. Effects have no owner
 * test: a laser or a meteor is destroyed, and a dragged plant
 * (EF_DRAGWOODDISK, EF_DRAGTREE) or a movable effect is pushed back, from
 * any shield. A mule dragging a plant into its own base passed, the plant
 * bounced, the drag pulled it in again: a zap again and again. Now the
 * shields leave dragged plants alone (the user: "make ignore the plants").
 *
 * The game closed after the last level. Winning level 24 (the level byte
 * reaches 0x18 in the win interface's Update, 0x62490) writes S\s.dat, the
 * file that unlocks the hidden game S.EXE (0x87f18, path selector 0x1765c
 * = 5), then puts a quit order (action 1) in this turn's record (*0x157f4)
 * and main (0x83f30) returns 1 to DOS: there was no ending, the DOS prompt
 * came back. In a window that looks like a crash. Now the block keeps the
 * s.dat write, sets gamefix_final_win and goes on to the main menu, as a
 * won skirmish does (its branch at 0x624d5 plugs in IFCTitle 0x84ad8);
 * once the menu is up, input.c starts the hidden game (s_exe_launch), which
 * opens with its credits, and the menu comes back when it ends.
 *
 * GWPORT_NO_FIX=1 leaves all fixes out. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
int queue_shift_override(void);   /* queue.c: Shift + click on your specialist */
int gamefix_plant_busy(uint32_t act)
{
    if (queue_shift_override()) { rezone = 0; return 0; }   /* the order is queued */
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
    if (queue_shift_override()) return 0;   /* a zone to queue */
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
uint32_t gf_shield_drag_back, gf_shield_drag_skip;   /* hookthunk.S */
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
    extern int buildkeys_unpicking;
    if (queue_shift_override() && !buildkeys_unpicking) return 2;   /* Shift: picked again, to place one more */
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

/* A tech level of its own (user, 2026-12-16; for the 1.2 patch too).
 *
 * v1.1 has one number per player, the level byte (player +0x6e7; the local
 * player's at data 0x18123): the campaign level - 1 (0..24, LEVELS\hdrco1..25)
 * and also the tech level, which sets the buildings on offer. The computer
 * players' bytes are only their tech level (theirs = yours + a table value,
 * 0x61cb4). The cheat mode's S in a level raises it (packet at 0x66c2c), so
 * raising the tech level also skipped campaign levels: the win adds one to
 * it (0x6238d), the briefing and the next level follow it.
 *
 * The port keeps the campaign level apart while a level runs:
 *   - entering a level (a new one, or loaded): campaign = the byte, and the
 *     byte = that level's tech level (its level number, level_tech below);
 *   - in the level the byte is the tech level: S raises only that;
 *   - Game::Save (0x4c350) writes the campaign level (the byte for the
 *     call) and then the tech level in a trailer after the game's 343958
 *     bytes ("TECH", the byte, 3 zero bytes; v1.1 reads only its own
 *     size); a Load takes it from there, a save without it starts at the
 *     level's tech level;
 *   - the win (0x623a1, hookthunk.S) stores campaign + 1;
 *   - leaving the level (not for the options screen) puts the campaign
 *     level back.
 * The options screen in between (save, load, back) keeps the level's state;
 * a Load there starts it again from the loaded byte. */
#define TL_LEVEL_BYTE 0x18123     /* local player's +0x6e7 (players 0x17a3c, 0x70d each) */
#define TL_CUR_PLAYER   0x17431
#define TL_PLAYER_SIZE  0x70d
#define TL_IFC_CURRENT  0x157e8
#define TL_IFC_PLUG_IN  0x157ec
#define TL_IFC_PULL_OUT 0x157f0
#define TL_IFC_PLS      0x85e9a     /* the level interface */
#define TL_IFC_OPTIONS  0x86034
#define TL_F_SAVE       0x4c350

int tech_active;                 /* a level is running (hookthunk.S reads it) */
int8_t tech_campaign;            /* its campaign level - 1 */
uint32_t tech_win_back;          /* 0x623a7 */
uint32_t tech_level_byte;        /* g_data_base + 0x18123 */
static int tech_on;              /* installed (not with GWPORT_NO_FIX) */
static int loaded;               /* the options screen's Load ran */
static int8_t last_tech = -1;
static int8_t pending_tech = -1; /* debug `tech N` before a level runs */
static int8_t loaded_tech = -1;  /* the loaded save's trailer */
#define TL_SAVE_SIZE    343958
#define TL_OPTIONS_THIS 0x85f04  /* IFCOptions; +4 the picked slot (0..7) */

/* each campaign level's tech level (level - 1 both): its own number */
static int8_t level_tech(int8_t level)
{
    return level;
}

static uint8_t *level_byte(void)
{
    return (uint8_t *)DPTR(TL_LEVEL_BYTE + TL_PLAYER_SIZE * (uint32_t)D8(TL_CUR_PLAYER));
}

/* vga.c: the options screen's Load button (or the autoload) */
void techlevel_loaded(void);
void techlevel_loaded(void)
{
    loaded = 1;
    loaded_tech = -1;
    if (!tech_on) return;
    char path[32];
    snprintf(path, sizeof path, "save\\save%d.sav", D8(TL_OPTIONS_THIS + 4));
    FILE *f = fopen(path, "rb");
    uint8_t t[8];
    if (f && !fseek(f, TL_SAVE_SIZE, SEEK_SET) && fread(t, 1, 8, f) == 8 && !memcmp(t, "TECH", 4) && t[4] <= 24)
        loaded_tech = (int8_t)t[4];
    if (f) fclose(f);
}

/* vga.c: between pullOut->PullOut() and plugIn->PlugIn() */
void techlevel_switch(uint32_t in);
void techlevel_switch(uint32_t in)
{
    if (!tech_on) return;
    uint32_t out = D32(TL_IFC_PULL_OUT);
    uint32_t pls = g_data_base + TL_IFC_PLS, opt = g_data_base + TL_IFC_OPTIONS;
    if (in == pls && (out != opt || loaded || !tech_active)) {
        uint8_t *b = level_byte();
        tech_campaign = (int8_t)*b;
        *b = (uint8_t)level_tech(tech_campaign);
        if (loaded && loaded_tech >= 0) *b = (uint8_t)loaded_tech;
        loaded_tech = -1;
        if (pending_tech >= 0) { *b = (uint8_t)pending_tech; pending_tech = -1; }
        last_tech = (int8_t)*b;
        tech_active = 1;
        gw_log("tech level: level %d starts at tech level %d", tech_campaign + 1, *b + 1);
    } else if (tech_active && out == pls && in != opt) {
        uint8_t *b = level_byte();
        if ((int8_t)*b != tech_campaign)
            gw_log("tech level: leaving level %d (tech level %d)", tech_campaign + 1, (int8_t)*b + 1);
        *b = (uint8_t)tech_campaign;
        tech_active = 0;
    }
    loaded = 0;
}

/* Game::Save: the campaign level goes into the file */
static void *orig_save;
uint32_t techlevel_save(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t techlevel_save(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (!tech_active) return wc_call(orig_save, a, d, b, c);
    char gpath[128];   /* the game's path buffer is reused during the save */
    snprintf(gpath, sizeof gpath, "%s", d ? (const char *)(uintptr_t)d : "");
    uint8_t *lb = level_byte(), keep = *lb;
    *lb = (uint8_t)tech_campaign;
    uint32_t r = wc_call(orig_save, a, d, b, c);
    *lb = keep;
    /* the trailer: the game's path ends in save\saveN.sav */
    const char *p = strrchr(gpath, '\\');
    int slot;
    if ((r & 0xff) && p && sscanf(p + 1, "save%d.sav", &slot) == 1 && slot >= 0 && slot <= 7) {
        char path[32];
        snprintf(path, sizeof path, "save\\save%d.sav", slot);
        FILE *f = fopen(path, "r+b");
        static const uint8_t z[3];
        if (f && !fseek(f, TL_SAVE_SIZE, SEEK_SET) && fwrite("TECH", 1, 4, f) == 4 && fwrite(&keep, 1, 1, f) == 1 && fwrite(z, 1, 3, f) == 3)
            gw_log("tech level: %s saved at level %d, tech level %d", path, tech_campaign + 1, (int8_t)keep + 1);
        if (f) fclose(f);
    }
    return r;
}

/* debug `tech N` (1..25): the tech level now, or when the next level starts;
 * returns 1 now, 0 later */
int techlevel_set(int n);
int techlevel_set(int n)
{
    if (!tech_on) return 0;
    if (n < 1) n = 1;
    if (n > 25) n = 25;
    if (!tech_active) { pending_tech = (int8_t)(n - 1); return 0; }
    *level_byte() = (uint8_t)(n - 1);
    return 1;
}

/* every input poll (hotkeys.c): the new tech level after S, or -1 */
int techlevel_poll(void);
int techlevel_poll(void)
{
    if (!tech_active) return -1;
    int8_t t = (int8_t)*level_byte();
    if (t == last_tech) return -1;
    last_tech = t;
    /* only on the level's own screen (a Load on the options screen changes it too) */
    return D32(TL_IFC_CURRENT) == g_data_base + TL_IFC_PLS && !D32(TL_IFC_PLUG_IN) ? t + 1 : -1;
}

static void techlevel_install(void)
{
    tech_on = 1;
    extern char wct_techlevel_save[], gf_win_thunk[];
    static const uint8_t sv[] = {0x51, 0x56, 0x57, 0x55, 0x81, 0xec, 0x94, 0x00, 0x00, 0x00};
    orig_save = hook_wrap(TL_F_SAVE, wct_techlevel_save, sizeof sv, sv, sizeof sv);
    /* mov %dh, 0x18123(%eax) (address relocated) */
    const uint8_t *c = (const uint8_t *)(uintptr_t)(g_code_base + 0x623a1);
    if (c[0] != 0x88 || c[1] != 0xb0 || *(const uint32_t *)(c + 2) != g_data_base + TL_LEVEL_BYTE)
        gw_fatal("techlevel: code at 0x623a1 differs - wrong GW.EXE version?");
    tech_win_back = g_code_base + 0x623a7;
    tech_level_byte = g_data_base + TL_LEVEL_BYTE;
    hook_jump(0x623a1, gf_win_thunk, NULL, 0);
}

/* 0x62495..0x624c0, the level-24 win (see the header):
 *   mov $5, bl; mov $s_dat_data, edx; mov $"s\s.dat", eax; mov bl, 0x1765c;
 *   mov $0x12, ebx; call 0x87f18;
 *   mov 0x157f4, eax; movb $1, 0xa(eax); movw $1, (eax); jmp 0x624ec
 * becomes the same with push eax / pop eax (this) around it, movb $1,
 * gamefix_final_win and jmp 0x624d5.
 * The data addresses are relocated, so they are copied from the code. */
volatile uint8_t gamefix_final_win;
static void final_win_install(void)
{
    uint8_t *c = (uint8_t *)(uintptr_t)(g_code_base + 0x62495);
    static const uint8_t tail[] = {0xc6, 0x40, 0x0a, 0x01, 0x66, 0xc7, 0x00, 0x01, 0x00, 0xeb, 0x2b};
    int32_t rel;
    memcpy(&rel, c + 0x18, 4);
    if (c[0] != 0xb3 || c[1] != 0x05 || c[2] != 0xba || c[7] != 0xb8 || c[12] != 0x88 || c[13] != 0x1d ||
        c[18] != 0xbb || c[19] != 0x12 || c[23] != 0xe8 || 0x624b1 + rel != 0x87f18 || c[28] != 0xa1 ||
        memcmp(c + 33, tail, sizeof tail))
        gw_fatal("gamefix: code at 0x62495 differs - wrong GW.EXE version?");
    uint8_t b[0x2c];
    int n = 0;
    b[n++] = 0x50;                                   /* push eax */
    memcpy(b + n, c, 23); n += 23;                   /* mov bl / edx / eax, mov bl -> 0x1765c, mov ebx */
    rel = 0x87f18 - (0x62495 + n + 5);
    b[n++] = 0xe8; memcpy(b + n, &rel, 4); n += 4;   /* call 0x87f18 */
    b[n++] = 0x58;                                   /* pop eax */
    uint32_t flag = (uint32_t)(uintptr_t)&gamefix_final_win;
    b[n++] = 0xc6; b[n++] = 0x05; memcpy(b + n, &flag, 4); n += 4; b[n++] = 1;   /* movb $1, flag */
    b[n] = 0xeb; b[n + 1] = (uint8_t)(0x624d5 - (0x62495 + n + 2)); n += 2;   /* jmp 0x624d5 */
    if (n > 0x2c) gw_fatal("gamefix: final win patch too long");
    memcpy(c, b, n);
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

    /* the level byte (player +0x6e7) past the campaign's 24 levels: no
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

    /* a dragged plant and the shields: see the header */
    static const uint8_t sd[] = {0x8b, 0x56, 0x23, 0x89, 0xf0, 0x89, 0x75, 0xe8};   /* mov 0x23(esi), edx; mov esi, eax; mov esi, -0x18(ebp) */
    extern char gf_shield_drag_thunk[];
    gf_shield_drag_back = g_code_base + 0x276f4;
    gf_shield_drag_skip = g_code_base + 0x27514;
    hook_jump(0x276ec, gf_shield_drag_thunk, sd, sizeof sd);

    final_win_install();
    techlevel_install();
}
