/* Replacing functions inside the loaded GW.EXE with our own code. */
#ifndef GW_HOOK_H
#define GW_HOOK_H

#include <stdint.h>

/* Overwrite the start of the game function at code offset `off` with a jump
 * to `target`. `expect` (may be NULL) holds the first bytes the original
 * function must have; the hook is refused if they differ, so a wrong address
 * fails loudly instead of corrupting code. */
void hook_jump(uint32_t off, void *target, const uint8_t *expect, int expect_len);

/* Redirect the `call rel32` instruction at code offset `off`, which must
 * currently call code offset `expect_callee`, to `target`. */
void hook_call(uint32_t off, void *target, uint32_t expect_callee);

/* Like hook_jump, but keeps the original callable: returns a trampoline that
 * runs the first `len` bytes of the original (whole, position-independent
 * instructions, at least 5 bytes; copied as they are in memory, so after
 * relocation and patching) and continues in the original. */
void *hook_wrap(uint32_t off, void *target, int len, const uint8_t *expect, int expect_len);

/* Functions rewritten in EngineRewrite (er_hooks.c): call counters */
enum { ER_DRAW_SINGLE_COLUMN, ER_DRAW_REFRESH_COLUMNS, ER_MAP_DRAW, ER_FRAG_COPY, ER_REFRESH_FROM_BSCREEN, ER_SCROLL_HANDLER, ER_DRAW_EDGE, ER_REGISTER_POINT, ER_RADAR_DOT, ER_HOOK_COUNT };
extern unsigned long er_calls[ER_HOOK_COUNT];

/* Install all replacements for GW.EXE v1.1 */
void hooks_install(void);

#endif
