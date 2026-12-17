/* Access to the loaded GW.EXE v1.1: its data (object 3) and code (object 1). */
#ifndef GW_GAME_H
#define GW_GAME_H

#include <stdint.h>

extern uint32_t g_code_base, g_code_size, g_data_base, g_data_size;

/* data object, by offset */
#define D8(off)  (*(uint8_t *)(uintptr_t)(g_data_base + (off)))
#define D16(off) (*(uint16_t *)(uintptr_t)(g_data_base + (off)))
#define D32(off) (*(uint32_t *)(uintptr_t)(g_data_base + (off)))
#define DPTR(off) ((void *)(uintptr_t)(g_data_base + (off)))

/* code object, by offset */
#define CODE(off) ((void *)(uintptr_t)(g_code_base + (off)))

/* Call a Watcom register-convention function: args in EAX, EDX, EBX, ECX. */
uint32_t wc_call(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx);
#define GAME_CALL(off, a, d, b, c) wc_call(CODE(off), (a), (d), (b), (c))

/* Call a game interrupt handler (ends in IRETD) as the CPU would. */
void irq_invoke(void *handler);
/* Same, with the general registers a mouse-driver event handler receives. */
void irq_invoke_regs(void *handler, uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx, uint32_t esi,
                     uint32_t edi);

uint32_t dos_get_vector(int n);

#endif
