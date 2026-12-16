/* A tech level of its own (user, 2026-12-16).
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
 *     call), so a loaded game starts at its level's tech level again;
 *   - the win (0x623a1, hookthunk.S) stores campaign + 1;
 *   - leaving the level (not for the options screen) puts the campaign
 *     level back.
 * The options screen in between (save, load, back) keeps the level's state;
 * a Load there starts it again from the loaded byte. */
#include <stdint.h>

#include "game.h"
#include "hook.h"
#include "trap.h"

#define LEVEL_BYTE   0x18123     /* local player's +0x6e7 (players 0x17a3c, 0x70d each) */
#define CUR_PLAYER   0x17431
#define PLAYER_SIZE  0x70d
#define IFC_CURRENT  0x157e8
#define IFC_PLUG_IN  0x157ec
#define IFC_PULL_OUT 0x157f0
#define IFC_PLS      0x85e9a     /* the level interface */
#define IFC_OPTIONS  0x86034
#define F_SAVE       0x4c350

int tech_active;                 /* a level is running (hookthunk.S reads it) */
int8_t tech_campaign;            /* its campaign level - 1 */
uint32_t tech_win_back;          /* 0x623a7 */
uint32_t tech_level_byte;        /* g_data_base + 0x18123 */
static int loaded;               /* the options screen's Load ran */
static int8_t last_tech = -1;
static int8_t pending_tech = -1; /* debug `tech N` before a level runs */

/* each campaign level's tech level (level - 1 both): its own number */
static int8_t level_tech(int8_t level)
{
    return level;
}

static uint8_t *level_byte(void)
{
    return (uint8_t *)DPTR(LEVEL_BYTE + PLAYER_SIZE * (uint32_t)D8(CUR_PLAYER));
}

/* vga.c: the options screen's Load button (or the autoload) */
void techlevel_loaded(void);
void techlevel_loaded(void)
{
    loaded = 1;
}

/* vga.c: between pullOut->PullOut() and plugIn->PlugIn() */
void techlevel_switch(uint32_t in);
void techlevel_switch(uint32_t in)
{
    uint32_t out = D32(IFC_PULL_OUT);
    uint32_t pls = g_data_base + IFC_PLS, opt = g_data_base + IFC_OPTIONS;
    if (in == pls && (out != opt || loaded || !tech_active)) {
        uint8_t *b = level_byte();
        tech_campaign = (int8_t)*b;
        *b = (uint8_t)level_tech(tech_campaign);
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
    uint8_t *lb = level_byte(), keep = *lb;
    *lb = (uint8_t)tech_campaign;
    uint32_t r = wc_call(orig_save, a, d, b, c);
    *lb = keep;
    return r;
}

/* debug `tech N` (1..25): the tech level now, or when the next level starts;
 * returns 1 now, 0 later */
int techlevel_set(int n);
int techlevel_set(int n)
{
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
    return D32(IFC_CURRENT) == g_data_base + IFC_PLS && !D32(IFC_PLUG_IN) ? t + 1 : -1;
}

void techlevel_install(void);
void techlevel_install(void)
{
    extern char wct_techlevel_save[], gf_win_thunk[];
    static const uint8_t sv[] = {0x51, 0x56, 0x57, 0x55, 0x81, 0xec, 0x94, 0x00, 0x00, 0x00};
    orig_save = hook_wrap(F_SAVE, wct_techlevel_save, sizeof sv, sv, sizeof sv);
    /* mov %dh, 0x18123(%eax) (address relocated) */
    const uint8_t *c = (const uint8_t *)(uintptr_t)(g_code_base + 0x623a1);
    if (c[0] != 0x88 || c[1] != 0xb0 || *(const uint32_t *)(c + 2) != g_data_base + LEVEL_BYTE)
        gw_fatal("techlevel: code at 0x623a1 differs - wrong GW.EXE version?");
    tech_win_back = g_code_base + 0x623a7;
    tech_level_byte = g_data_base + LEVEL_BYTE;
    hook_jump(0x623a1, gf_win_thunk, NULL, 0);
}
