/* The goop capacity in the goop number's tooltip (GOALS "Goop capacity").
 *
 * Resting the pointer on a panel gadget shows its help text in a small
 * tooltip. The texts are built by 0x142f0 (eax = the gadget, id at +0xc)
 * into the buffer at *data 0x14ca8 and handed to 0x518b0 (eax = the help
 * display at data 0x80bcc, edx = the gadget, ebx = the text) at 0x14509.
 * For the goop number (id 0xf) the game only names the loose goop,
 * TheBase+2: the base's goop is that plus the stored goop TheBase+6, which
 * the capacity TheBase+0x145 limits (players at data 0x17a3c, 0x70d bytes
 * each, the local one at 0x17431; TheBase at +0x4a1). The text is
 * "Goop-O-Meter: (extra 71 GOOP)" in the level-2 save, whose panel shows
 * 671 with 600 stored of 600. The port adds the storage and its capacity. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "er.h"
#include "game.h"
#include "hook.h"
#include "trap.h"

#define HELP_SET_CALL 0x14509   /* call 0x518b0 at the end of 0x142f0 */
#define HELP_SET      0x518b0
#define GADGET_GOOP   0x0f
#define LOCAL_PLAYER  0x17431
#define PLAYERS       0x17a3c
#define PLAYER_SIZE   0x70d
#define BASE_OFF      0x4a1

uint32_t goophelp_set(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t goophelp_set(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (d && b && *(uint16_t *)(uintptr_t)(d + 0xc) == GADGET_GOOP) {
        /* "Goop-O-Meter: (extra 71 GOOP)" -> "... (extra 71 GOOP)  Storage
         * 600 / 600": a copy, so the game's buffer size does not matter */
        static char text[160];
        const uint8_t *base = DPTR(PLAYERS + (uint32_t)D8(LOCAL_PLAYER) * PLAYER_SIZE + BASE_OFF);
        uint32_t stored = *(const uint32_t *)(base + 6), cap = *(const uint32_t *)(base + 0x145);
        snprintf(text, sizeof text, "%.100s  Storage %u / %u", (const char *)(uintptr_t)b,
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
