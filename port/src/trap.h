/* Native execution of the original DOS code: DOS calls, DPMI calls and port
 * I/O are privileged on Windows and raise exceptions. A vectored exception
 * handler decodes the faulting instruction and emulates it. */
#ifndef GW_TRAP_H
#define GW_TRAP_H

#include <stdint.h>
#include <windows.h>

#define CF_FLAG 0x0001u
#define ZF_FLAG 0x0040u

static inline void set_cf(CONTEXT *c, int on) { if (on) c->EFlags |= CF_FLAG; else c->EFlags &= ~CF_FLAG; }

/* low 8/16 bit register helpers */
#define AL(c) ((uint8_t)(c)->Eax)
#define AH(c) ((uint8_t)((c)->Eax >> 8))
#define AX(c) ((uint16_t)(c)->Eax)
#define BX(c) ((uint16_t)(c)->Ebx)
#define CX(c) ((uint16_t)(c)->Ecx)
#define DX(c) ((uint16_t)(c)->Edx)
#define BL(c) ((uint8_t)(c)->Ebx)
#define DL(c) ((uint8_t)(c)->Edx)
static inline void set_ax(CONTEXT *c, uint16_t v) { c->Eax = (c->Eax & 0xFFFF0000u) | v; }
static inline void set_al(CONTEXT *c, uint8_t v) { c->Eax = (c->Eax & 0xFFFFFF00u) | v; }
static inline void set_ah(CONTEXT *c, uint8_t v) { c->Eax = (c->Eax & 0xFFFF00FFu) | (uint32_t)v << 8; }
static inline void set_bx(CONTEXT *c, uint16_t v) { c->Ebx = (c->Ebx & 0xFFFF0000u) | v; }
static inline void set_cx(CONTEXT *c, uint16_t v) { c->Ecx = (c->Ecx & 0xFFFF0000u) | v; }
static inline void set_dx(CONTEXT *c, uint16_t v) { c->Edx = (c->Edx & 0xFFFF0000u) | v; }

void trap_install(void);
/* Debug: sample the code that writes a buffer (see trap.c). */
void trap_watch_arm(void *base, uint32_t len);
void trap_watch_stop(void);
void trap_hwbp_arm(const uint32_t *addrs, int n, uint32_t rw_mask);   /* bit i: slot i also on reads */
void trap_hwbp_report(void);

/* Emulators. Return 1 if handled. */
int dos_int21(CONTEXT *c);
int dpmi_int31(CONTEXT *c);
int bios_int(int num, CONTEXT *c);
int port_in(uint16_t port, int size, uint32_t *value);
int port_out(uint16_t port, int size, uint32_t value);

/* Flat data selector of this process, handed to the game wherever DOS/4GW
 * would give it a selector for flat memory. */
extern uint16_t g_flat_ds;

/* Fake selectors for memory blocks (see dpmi.c) */
uint16_t sel_alloc(uint32_t base, uint32_t size);
uint32_t sel_base(uint16_t sel);
void sel_free(uint16_t sel);
int sel_is_fake(uint16_t sel);

/* Last fake selector the game tried to load into ES (see trap.c) */
extern uint16_t g_virtual_es;

/* Set by an emulated call that returns a selector in ES (applied by trap.c) */
extern uint16_t g_result_es;

void gw_backtrace(CONTEXT *c);
void gw_log(const char *fmt, ...);
void gw_fatal(const char *fmt, ...);
void gw_exit(int code);

#endif
