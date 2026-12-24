#include "hook.h"

#include <string.h>

#include "trap.h"

extern uint32_t g_code_base, g_code_size;

void hook_jump(uint32_t off, void *target, const uint8_t *expect, int expect_len)
{
    uint8_t *p = (uint8_t *)(uintptr_t)(g_code_base + off);
    if (off + 5 > g_code_size)
        gw_fatal("hook at %06x outside code", off);
    if (expect && memcmp(p, expect, expect_len) != 0)
        gw_fatal("hook at %06x: unexpected code (%02x %02x %02x %02x) - wrong GW.EXE version?",
                 off, p[0], p[1], p[2], p[3]);
    int32_t rel = (int32_t)((uintptr_t)target - (uintptr_t)(p + 5));
    p[0] = 0xE9;
    memcpy(p + 1, &rel, 4);
}

void hook_call(uint32_t off, void *target, uint32_t expect_callee)
{
    uint8_t *p = (uint8_t *)(uintptr_t)(g_code_base + off);
    if (off + 5 > g_code_size)
        gw_fatal("call hook at %06x outside code", off);
    int32_t rel;
    memcpy(&rel, p + 1, 4);
    if (p[0] != 0xE8 || off + 5 + (uint32_t)rel != expect_callee)
        gw_fatal("call hook at %06x: not a call to %06x - wrong GW.EXE version?", off, expect_callee);
    rel = (int32_t)((uintptr_t)target - (uintptr_t)(p + 5));
    memcpy(p + 1, &rel, 4);
}

void *hook_wrap(uint32_t off, void *target, int len, const uint8_t *expect, int expect_len)
{
    static uint8_t *pool;
    static int used;
    if (!pool) pool = VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    if (len < 5 || used + len + 5 > 4096)
        gw_fatal("hook_wrap at %06x: bad prologue length", off);
    uint8_t *p = (uint8_t *)(uintptr_t)(g_code_base + off);
    if (expect && memcmp(p, expect, expect_len) != 0)
        gw_fatal("hook at %06x: unexpected code (%02x %02x %02x %02x) - wrong GW.EXE version?",
                 off, p[0], p[1], p[2], p[3]);
    uint8_t *t = pool + used;
    memcpy(t, p, len);
    int32_t rel = (int32_t)((uintptr_t)(p + len) - (uintptr_t)(t + len + 5));
    t[len] = 0xE9;
    memcpy(t + len + 1, &rel, 4);
    used += (len + 5 + 15) & ~15;
    hook_jump(off, target, NULL, 0);
    return t;
}

void cd_hooks_install(void);
void video_hooks_install(void);
void mem_hooks_install(void);
void er_hooks_install(void);
void movie_hooks_install(void);
void gamefix_install(void);
void sound_hooks_install(void);

void hooks_install(void)
{
    mem_hooks_install();
    cd_hooks_install();
    sound_hooks_install();
    video_hooks_install();
    er_hooks_install();
    movie_hooks_install();
    gamefix_install();
    { void balance_install(void); balance_install(); }
    { void buildkeys_install(void); buildkeys_install(); }
    { void modern_install(void); modern_install(); }
    { void queue_install(void); queue_install(); }
}
