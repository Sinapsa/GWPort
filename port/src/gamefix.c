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
 * specialist is dead or dying. GWPORT_NO_FIX=1 leaves it out. */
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
}
