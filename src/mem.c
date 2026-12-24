/* The game's memory pools.
 *
 * On first use the game (0x821f0) collects every DOS memory block and every
 * extended memory block it can get into a pool table and a free list. DOS
 * blocks are those with a non-zero selector; their addresses are computed as
 * segment << 4. Our DOS blocks have made-up segments (see dpmi.c), so after
 * the original has built its tables their addresses are translated to where
 * the memory really is. */
#include "game.h"
#include "hook.h"
#include "trap.h"

#define POOL_ENTRIES 256
#define FREE_NODES   256
/* GW.EXE's (S.EXE's: mem_hooks_install_s) */
static uint32_t POOL_TABLE = 0x86c40;   /* 256 x {u32 linear, u32 selector, u32 size} */
static uint32_t FREE_LIST = 0x87840;    /* 256 x 18-byte nodes {u32 linear, u32 size, next, prev, ...} */

uint32_t dos_fake_to_real(uint32_t linear);

static void *orig_setup_pools;
static int translated;

uint32_t mem_setup_pools(void)
{
    uint32_t r = wc_call(orig_setup_pools, 0, 0, 0, 0);
    if (!translated) {
        translated = 1;
        int n = 0;
        for (int i = 0; i < POOL_ENTRIES; i++) {
            uint32_t *e = DPTR(POOL_TABLE + i * 12);
            if (e[1] && e[0]) {
                e[0] = dos_fake_to_real(e[0]);
                n++;
            }
        }
        for (int i = 0; i < FREE_NODES; i++) {
            uint32_t *node = DPTR(FREE_LIST + i * 18);
            node[0] = dos_fake_to_real(node[0]);
        }
        gw_log("memory pools: %d DOS block(s) relocated", n);
        extern int g_s_exe_mode;
        if (g_s_exe_mode) {
            void mem_budget_grow(uint32_t more);
            mem_budget_grow(16u << 20);
        }
    }
    return r;
}

void mem_hooks_install(void)
{
    extern char wct_mem_setup_pools[];
    static const uint8_t prologue[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55};
    orig_setup_pools = hook_wrap(0x821f0, wct_mem_setup_pools, sizeof(prologue), prologue, sizeof(prologue));
}

/* S.EXE (s_exe.c) has the same memory library: setup at code 0x17f6c */
void mem_hooks_install_s(void)
{
    extern char wct_mem_setup_pools[];
    static const uint8_t prologue[] = {0x53, 0x51, 0x52, 0x57, 0x55};
    POOL_TABLE = 0x14fe38;
    FREE_LIST = 0x150a38;
    orig_setup_pools = hook_wrap(0x17f6c, wct_mem_setup_pools, sizeof(prologue), prologue, sizeof(prologue));
}
