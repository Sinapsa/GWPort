/* Replacing functions inside the loaded GW.EXE with our own code. */
#ifndef GW_HOOK_H
#define GW_HOOK_H

#include <stdint.h>

/* Overwrite the start of the game function at code offset `off` with a jump
 * to `target`. `expect` (may be NULL) holds the first bytes the original
 * function must have; the hook is refused if they differ, so a wrong address
 * fails loudly instead of corrupting code. */
void hook_jump(uint32_t off, void *target, const uint8_t *expect, int expect_len);

/* Install all replacements for GW.EXE v1.1 */
void hooks_install(void);

#endif
