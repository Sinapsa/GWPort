/* Gameplay balance (GOALS "Gameplay balance"; not an original-game fix, so
 * not in gamefix.c or the 1.2 patch).
 *
 * Plants spread more slowly as the map fills up (user, 2026-12-15). The game
 * allows 512 plants (count s16 at data 0x1af7a; Plant::Create 0x46b60
 * refuses the 513th). Plant::Update seeds when the plant's age (+0x2f) is a
 * multiple of its species' seedTime (species +0x18, 0x47301..0x47314): it
 * walks `range` random steps (+0x19) and calls Plant::Create at 0x47588.
 * The botanists plant through another path (0x3353d), so this is only the
 * plants' own spread, for every player alike.
 *
 * From 256 plants a seeding goes ahead with the chance (1 - fill)^(6 /
 * seedTime), fill = (plants - 256) / 256: at 384 plants a seedTime-3
 * species seeds 1 time in 4, seedTime 5 about 4 times in 9; at 480 plants
 * 1 in 60 and 1 in 12. The fastest species are slowed the most, so one
 * species cannot take the last room. The chance is drawn from the game's
 * own random numbers (seed u16 at data 0x1747e, x 0xe62d, (seed >> 8);
 * counter 0x17476 + 1, as the game does), so every machine in a network
 * game draws the same.
 *
 * GWPORT_PLANT_BALANCE=0 (launcher Options) turns it off. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include "game.h"
#include "hook.h"
#include "trap.h"

#define PLANT_COUNT 0x1af7a
#define RNG_SEED    0x1747e
#define RNG_COUNT   0x17476
#define FREE_FROM   256
#define PLANT_MAX   512

uint32_t bal_seed_go, bal_seed_skip;   /* 0x4731a / 0x475a0 (hookthunk.S) */
static unsigned long tried, refused;

static unsigned game_random(void)   /* 0..255, as 0x47367 */
{
    uint16_t s = (uint16_t)(D16(RNG_SEED) * 0xe62du);
    D16(RNG_SEED) = s;
    D32(RNG_COUNT) += 1;
    return (unsigned)(s >> 8);
}

/* hookthunk.S: a plant is about to seed (eax = the plant, edx = its species
 * entry); 1 = go on, 0 = not this time */
int balance_plant_seed(uint32_t plant, uint32_t species);
int balance_plant_seed(uint32_t plant, uint32_t species)
{
    int n = (int16_t)D16(PLANT_COUNT);
    if (n < FREE_FROM) return 1;
    int seed_time = ((const uint8_t *)(uintptr_t)species)[0x18];
    if (seed_time < 1) seed_time = 1;
    double fill = (double)(n - FREE_FROM) / (PLANT_MAX - FREE_FROM);
    if (fill > 1) fill = 1;
    double chance = pow(1 - fill, 6.0 / seed_time);
    tried++;
    if (game_random() < chance * 256) return 1;
    if (++refused % 200 == 0)
        gw_log("balance: plants %d, %lu of %lu seedings held back", n, refused, tried);
    return 0;
}

void balance_install(void);
void balance_install(void)
{
    const char *e = getenv("GWPORT_PLANT_BALANCE");
    if (e && *e == '0') { gw_log("balance: plant spread as v1.1"); return; }
    /* test %edx,%edx; jne 0x475a0 (rel32) */
    static const uint8_t at[] = {0x85, 0xd2, 0x0f, 0x85, 0x86, 0x02, 0x00, 0x00};
    extern char gf_plant_seed_thunk[];
    bal_seed_go = g_code_base + 0x4731a;
    bal_seed_skip = g_code_base + 0x475a0;
    hook_jump(0x47312, gf_plant_seed_thunk, at, sizeof at);
    gw_log("balance: plants spread more slowly from %d plants", FREE_FROM);
}
