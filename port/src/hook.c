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

void cd_hooks_install(void);

void hooks_install(void)
{
    cd_hooks_install();
}
