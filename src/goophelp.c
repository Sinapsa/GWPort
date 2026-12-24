/* The goop capacity in the goop storage meter's tooltip (GOALS "Goop capacity").
 *
 * Resting the pointer on a panel gadget shows its help text in a small
 * tooltip. The texts are built by 0x142f0 (eax = the gadget, id at +0xc)
 * into the buffer at *data 0x14ca8 and handed to 0x518b0 (eax = the help
 * display at data 0x80bcc, edx = the gadget, ebx = the text) at 0x14509.
 * The goop storage meter (id 0x10, left of the number) gives only the
 * percentage of the capacity, and the number (id 0xf) only the loose goop,
 * TheBase+2: the base's goop is that plus the stored goop TheBase+6, which
 * the capacity TheBase+0x145 limits (players at data 0x17a3c, 0x70d bytes
 * each, the local one at 0x17431; TheBase at +0x4a1). The port adds the
 * stored goop and the capacity to the storage meter's text: "100% of GOOP
 * storage capacity (600 / 600)" in the level-2 save (panel: 671 = 71 loose
 * + 600 stored). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "er.h"
#include "game.h"
#include "hook.h"
#include "trap.h"

#define HELP_SET_CALL 0x14509   /* call 0x518b0 at the end of 0x142f0 */
#define HELP_SET      0x518b0
#define GADGET_STORE  0x10   /* the goop storage meter left of the number (0xf) */
#define LOCAL_PLAYER  0x17431
#define PLAYERS       0x17a3c
#define PLAYER_SIZE   0x70d
#define BASE_OFF      0x4a1

uint32_t goophelp_set(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t goophelp_set(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (d && b && *(uint16_t *)(uintptr_t)(d + 0xc) == GADGET_STORE) {
        /* "100% of GOOP storage capacity" -> "... capacity (600 / 600)": a
         * copy, so the game's buffer size does not matter */
        static char text[160];
        const uint8_t *base = DPTR(PLAYERS + (uint32_t)D8(LOCAL_PLAYER) * PLAYER_SIZE + BASE_OFF);
        uint32_t stored = *(const uint32_t *)(base + 6), cap = *(const uint32_t *)(base + 0x145);
        snprintf(text, sizeof text, "%.100s (%u / %u)", (const char *)(uintptr_t)b,
                 (unsigned)stored, (unsigned)cap);
        b = (uint32_t)(uintptr_t)text;
    }
    return GAME_CALL(HELP_SET, a, d, b, c);
}

void goophelp_install(void);
void goophelp_install(void)
{
    extern char wct_goophelp_set[];
    hook_call(HELP_SET_CALL, wct_goophelp_set, HELP_SET);
}
