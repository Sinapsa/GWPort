#include "trap.h"

#include <stdio.h>
#include <string.h>

uint16_t g_flat_ds;
uint32_t g_code_base, g_code_size, g_data_base, g_data_size;   /* GW.EXE object 1, for readable crash reports */

void gw_backtrace(CONTEXT *c);

static void dump_context(const char *why, CONTEXT *c)
{
    const uint8_t *ip = (const uint8_t *)(uintptr_t)c->Eip;
    gw_log("%s at eip=%08lx (code+%06lx)  bytes %02x %02x %02x %02x %02x %02x", why, c->Eip,
           c->Eip - g_code_base, ip[0], ip[1], ip[2], ip[3], ip[4], ip[5]);
    gw_log("  eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx ebp=%08lx esp=%08lx",
           c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
    gw_backtrace(c);
}

void gw_backtrace(CONTEXT *c)
{
    /* likely return addresses on the stack (values pointing into game code) */
    const uint32_t *sp = (const uint32_t *)(uintptr_t)c->Esp;
    char line[512];
    int n = 0, found = 0;
    n += snprintf(line + n, sizeof(line) - n, "  stack code refs:");
    for (int i = 0; i < 256 && found < 12; i++) {
        uint32_t v = sp[i];
        if (v - g_code_base < g_code_size) {
            n += snprintf(line + n, sizeof(line) - n, " +%06x", v - g_code_base);
            found++;
        }
    }
    gw_log("%s", line);
}

uint16_t g_virtual_es;
uint16_t g_result_es;

static uint32_t *reg32(CONTEXT *c, int r)
{
    switch (r & 7) {
    case 0: return (uint32_t *)&c->Eax;
    case 1: return (uint32_t *)&c->Ecx;
    case 2: return (uint32_t *)&c->Edx;
    case 3: return (uint32_t *)&c->Ebx;
    case 4: return (uint32_t *)&c->Esp;
    case 5: return (uint32_t *)&c->Ebp;
    case 6: return (uint32_t *)&c->Esi;
    default: return (uint32_t *)&c->Edi;
    }
}

/* Decode a 32-bit ModRM operand at p. Returns its length (modrm + sib + disp)
 * and either *is_reg/*regno or the effective address in *ea. */
static int decode_modrm(CONTEXT *c, const uint8_t *p, int *is_reg, int *regno, uint32_t *ea)
{
    uint8_t m = p[0];
    int mod = m >> 6, rm = m & 7, len = 1;
    *is_reg = 0;
    if (mod == 3) {
        *is_reg = 1;
        *regno = rm;
        return 1;
    }
    uint32_t addr = 0;
    if (rm == 4) {
        uint8_t sib = p[1];
        len++;
        int base = sib & 7, idx = (sib >> 3) & 7, scale = sib >> 6;
        if (idx != 4) addr += *reg32(c, idx) << scale;
        if (base == 5 && mod == 0) {
            addr += *(const uint32_t *)(p + len);
            len += 4;
        } else {
            addr += *reg32(c, base);
        }
    } else if (rm == 5 && mod == 0) {
        addr = *(const uint32_t *)(p + 1);
        len += 4;
    } else {
        addr = *reg32(c, rm);
    }
    if (mod == 1) { addr += (int8_t)p[len]; len += 1; }
    else if (mod == 2) { addr += *(const int32_t *)(p + len); len += 4; }
    *ea = addr;
    return len;
}

/* mov Sreg, r/m16 with a selector Windows rejects. Fake selectors loaded into
 * ES are remembered (for DOS calls that take ES) and ES keeps the flat value. */
static int emulate_mov_sreg(CONTEXT *c, const uint8_t *ip, int len)
{
    int is_reg, regno;
    uint32_t ea;
    int sreg = (ip[len + 1] >> 3) & 7;
    int ml = decode_modrm(c, ip + len + 1, &is_reg, &regno, &ea);
    uint16_t val = is_reg ? (uint16_t)*reg32(c, regno) : *(const uint16_t *)(uintptr_t)ea;
    if (sreg == 0 && (sel_is_fake(val) || val == 0)) {
        g_virtual_es = val;
        c->SegEs = g_flat_ds;
        return len + 1 + ml;
    }
    gw_log("cannot load selector %04x into segment register %d", val, sreg);
    return 0;
}

/* Returns length of emulated instruction, or 0 if not ours. */
static int emulate(CONTEXT *c)
{
    const uint8_t *ip = (const uint8_t *)(uintptr_t)c->Eip;
    int len = 0;
    int opsize16 = 0, rep = 0;
    while (ip[len] == 0x66 || ip[len] == 0xF3 || ip[len] == 0xF2) {
        if (ip[len] == 0x66) opsize16 = 1;
        else rep = 1;
        len++;
    }
    uint8_t op = ip[len];
    int size = (op & 1) ? (opsize16 ? 2 : 4) : 1;
    uint32_t v;

    switch (op) {
    case 0x8E: /* mov Sreg, r/m16 */
        return emulate_mov_sreg(c, ip, len);
    case 0xCD: { /* int imm8 */
        int num = ip[len + 1];
        int ok;
        uint8_t ah = AH(c);
        g_result_es = 0;
        if (num == 0x21) ok = dos_int21(c);
        else if (num == 0x31) ok = dpmi_int31(c);
        else ok = bios_int(num, c);
        if (!ok) {
            dump_context("unhandled interrupt", c);
            gw_fatal("Unhandled int %02xh (ax=%04x)", num, AX(c));
        }
        int n = len + 2;
        if (g_result_es) {
            /* Windows ignores segment register changes made here, so a call
             * that returns a value in ES (int 21h/35h) also gets the next
             * instruction emulated if it copies ES: "mov r16/r32, es". */
            const uint8_t *nx = ip + n;
            int p = (nx[0] == 0x66) ? 1 : 0;
            if (nx[p] == 0x8C && (nx[p + 1] & 0xF8) == 0xC0) {
                uint32_t *r = reg32(c, nx[p + 1] & 7);
                *r = (*r & 0xFFFF0000u) | g_result_es;
                n += p + 2;
            } else {
                gw_log("int %02xh/%02xh returns ES but caller reads it in an unsupported way", num, ah);
            }
        }
        return n;
    }
    case 0xE4: case 0xE5: /* in al/eax, imm8 */
        port_in(ip[len + 1], size, &v);
        if (size == 1) set_al(c, (uint8_t)v);
        else if (size == 2) set_ax(c, (uint16_t)v);
        else c->Eax = v;
        return len + 2;
    case 0xEC: case 0xED: /* in al/eax, dx */
        port_in(DX(c), size, &v);
        if (size == 1) set_al(c, (uint8_t)v);
        else if (size == 2) set_ax(c, (uint16_t)v);
        else c->Eax = v;
        return len + 1;
    case 0xE6: case 0xE7:
        port_out(ip[len + 1], size, c->Eax);
        return len + 2;
    case 0xEE: case 0xEF:
        port_out(DX(c), size, c->Eax);
        return len + 1;
    case 0x6E: case 0x6F: { /* outs */
        uint32_t n = rep ? c->Ecx : 1;
        for (; n; n--) {
            uint32_t val = 0;
            memcpy(&val, (void *)(uintptr_t)c->Esi, size);
            port_out(DX(c), size, val);
            c->Esi += (c->EFlags & 0x400) ? -size : size;
        }
        if (rep) c->Ecx = 0;
        return len + 1;
    }
    case 0x6C: case 0x6D: { /* ins */
        uint32_t n = rep ? c->Ecx : 1;
        for (; n; n--) {
            port_in(DX(c), size, &v);
            memcpy((void *)(uintptr_t)c->Edi, &v, size);
            c->Edi += (c->EFlags & 0x400) ? -size : size;
        }
        if (rep) c->Ecx = 0;
        return len + 1;
    }
    case 0xFA: /* cli */
    case 0xFB: /* sti */
        return len + 1;
    case 0xF4: /* hlt: wait for "interrupt" */
        Sleep(1);
        return len + 1;
    }
    return 0;
}

/* BIOS data area (0x400-0x4FF) can't be mapped on Windows; reads of it are
 * emulated. Only the timer tick count at 0x46C is meaningful. */
static uint32_t bda_value(uint32_t addr, int size)
{
    static LARGE_INTEGER freq, start;
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&start);
    }
    uint8_t bda[0x100];
    memset(bda, 0, sizeof(bda));
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    uint32_t ticks = (uint32_t)((double)(now.QuadPart - start.QuadPart) * 1193182.0 / 65536.0 / freq.QuadPart);
    memcpy(bda + 0x6C, &ticks, 4);
    uint32_t v = 0;
    uint32_t off = addr - 0x400;
    memcpy(&v, bda + off, off + size <= 0x100 ? size : 0x100 - off);
    return v;
}

/* mov r, [m] forms: 8A/8B (+66), 0F B6/B7 (movzx), 3B/39 cmp not needed yet */
static int emulate_bda_read(CONTEXT *c, uint32_t addr)
{
    const uint8_t *ip = (const uint8_t *)(uintptr_t)c->Eip;
    int len = 0, opsize16 = 0;
    if (ip[len] == 0x66) { opsize16 = 1; len++; }
    int is_reg, regno;
    uint32_t ea;
    if (ip[len] == 0x8B || ip[len] == 0x8A) {
        int size = ip[len] == 0x8A ? 1 : opsize16 ? 2 : 4;
        int ml = decode_modrm(c, ip + len + 1, &is_reg, &regno, &ea);
        if (is_reg) return 0;
        uint32_t v = bda_value(addr, size), *r = reg32(c, (ip[len + 1] >> 3) & 7);
        if (size == 4) *r = v;
        else if (size == 2) *r = (*r & 0xFFFF0000u) | v;
        else if (((ip[len + 1] >> 3) & 7) < 4) *r = (*r & 0xFFFFFF00u) | v;
        else { r = reg32(c, ((ip[len + 1] >> 3) & 7) - 4); *r = (*r & 0xFFFF00FFu) | v << 8; }
        return len + 1 + ml;
    }
    if (ip[len] == 0x0F && (ip[len + 1] == 0xB6 || ip[len + 1] == 0xB7)) {
        int ml = decode_modrm(c, ip + len + 2, &is_reg, &regno, &ea);
        if (is_reg) return 0;
        *reg32(c, (ip[len + 2] >> 3) & 7) = bda_value(addr, ip[len + 1] == 0xB6 ? 1 : 2);
        return len + 2 + ml;
    }
    gw_log("BIOS data area read at %03lx by unsupported instruction %02x %02x", (unsigned long)addr, ip[0], ip[1]);
    return 0;
}

/* ------------------------------------------------- write sampling (debug)
 * trap_watch_arm() makes a buffer read-only; the first write to each page
 * records the writing instruction and unprotects that page. Re-arming at
 * every frame samples which code writes the buffer. */
#define WATCH_MAX 256
static uintptr_t watch_lo, watch_hi;
static uintptr_t watch_exact_lo, watch_exact_hi;   /* 0 = count every write in the pages */
static struct { uint32_t eip, ret, count, chain[8], fields; } watch_hits[WATCH_MAX];
static uint32_t watch_stride;   /* >0: also record (address - base) % stride per writer */
static int watch_nhits;

void trap_watch_arm(void *base, uint32_t len)
{
    uintptr_t lo = (uintptr_t)base & ~(uintptr_t)4095, hi = ((uintptr_t)base + len + 4095) & ~(uintptr_t)4095;
    DWORD old;
    watch_lo = lo;
    watch_hi = hi;
    watch_exact_lo = (uintptr_t)base;
    watch_exact_hi = (uintptr_t)base + len;
    watch_stride = 14;
    if (!VirtualProtect((void *)lo, hi - lo, PAGE_READONLY, &old))
        gw_log("watch: protect %08lx-%08lx failed (%lu)", (unsigned long)lo, (unsigned long)hi, GetLastError());
}

void trap_watch_stop(void)
{
    DWORD old;
    if (watch_hi) VirtualProtect((void *)watch_lo, watch_hi - watch_lo, PAGE_READWRITE, &old);
    watch_lo = watch_hi = 0;
    for (int i = 0; i < watch_nhits; i++)
        gw_log("watch: writer %06lx fields %04lx x%lu, stack %06lx %06lx %06lx %06lx %06lx %06lx %06lx %06lx",
               (unsigned long)watch_hits[i].eip, (unsigned long)watch_hits[i].fields, (unsigned long)watch_hits[i].count,
               (unsigned long)watch_hits[i].chain[0], (unsigned long)watch_hits[i].chain[1],
               (unsigned long)watch_hits[i].chain[2], (unsigned long)watch_hits[i].chain[3],
               (unsigned long)watch_hits[i].chain[4], (unsigned long)watch_hits[i].chain[5],
               (unsigned long)watch_hits[i].chain[6], (unsigned long)watch_hits[i].chain[7]);
}

extern uint8_t gw_image[];

static int watch_fault(CONTEXT *c, uintptr_t addr)
{
    if (addr < watch_lo || addr >= watch_hi) return 0;
    if (addr < watch_exact_lo || addr >= watch_exact_hi) {
        /* a neighbour on the same page: let it through, unwatched until re-armed */
        DWORD o;
        VirtualProtect((void *)(addr & ~(uintptr_t)4095), 4096, PAGE_READWRITE, &o);
        return 1;
    }
    uint32_t eip = c->Eip - (uint32_t)(uintptr_t)gw_image;
    uint32_t ret = *(uint32_t *)(uintptr_t)c->Esp - (uint32_t)(uintptr_t)gw_image;
    int i;
    for (i = 0; i < watch_nhits && watch_hits[i].eip != eip; i++) {}
    if (i == watch_nhits && watch_nhits < WATCH_MAX) {
        watch_hits[i].eip = eip;
        watch_hits[i].ret = ret;
        watch_nhits++;
        /* likely return addresses on the stack: point just after a call.
         * No logging here: the timer thread may suspend us while we hold a
         * C runtime lock (see irq.c). */
        int found = 0;
        const uint32_t *sp = (const uint32_t *)(uintptr_t)c->Esp;
        MEMORY_BASIC_INFORMATION mbi;
        int limit = 0;
        if (VirtualQuery(sp, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT) {
            uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
            limit = (int)((end - (uintptr_t)sp) / 4);
            if (limit > 512) limit = 512;
        }
        for (int k = 0; k < limit && found < 8; k++) {
            uint32_t off = sp[k] - g_code_base;
            if (off < 5 || off >= g_code_size || *(uint8_t *)(uintptr_t)(sp[k] - 5) != 0xE8) continue;
            watch_hits[i].chain[found++] = off;
        }
    }
    if (i < watch_nhits) {
        watch_hits[i].count++;
        if (watch_stride) watch_hits[i].fields |= 1u << ((addr - watch_exact_lo) % watch_stride);
    }
    DWORD old;
    BOOL ok = VirtualProtect((void *)(addr & ~(uintptr_t)4095), 4096, PAGE_READWRITE, &old);
    (void)ok;
    return 1;
}

/* Hardware write breakpoints (debugging): trap_hwbp_arm() loads up to four
 * byte addresses into DR0..DR3 through a private exception; each write to
 * one records the writing code (game offsets) and its call chain. */
#define HWBP_EXCEPTION 0xE0475701u
static uint32_t hwbp_addr[4], hwbp_rw;
static int hwbp_n;
static struct { uint32_t eip, slot, count, chain[4]; } hwbp_hits[64];
static int hwbp_nhits;

void trap_hwbp_arm(const uint32_t *addrs, int n, uint32_t rw_mask)
{
    hwbp_rw = rw_mask;
    hwbp_n = n > 4 ? 4 : n;
    for (int i = 0; i < hwbp_n; i++) hwbp_addr[i] = addrs[i];
    RaiseException(HWBP_EXCEPTION, 0, 0, NULL);
}

void trap_hwbp_report(void)
{
    for (int i = 0; i < hwbp_nhits; i++)
        gw_log("hwbp: slot %lu writer %06lx x%lu, chain %06lx %06lx %06lx %06lx",
               (unsigned long)hwbp_hits[i].slot, (unsigned long)hwbp_hits[i].eip,
               (unsigned long)hwbp_hits[i].count, (unsigned long)hwbp_hits[i].chain[0],
               (unsigned long)hwbp_hits[i].chain[1], (unsigned long)hwbp_hits[i].chain[2],
               (unsigned long)hwbp_hits[i].chain[3]);
}

static void hwbp_hit(CONTEXT *c)
{
    uint32_t slot = 0;
    while (slot < 4 && !(c->Dr6 & (1u << slot))) slot++;
    uint32_t eip = c->Eip - g_code_base;
    int i;
    for (i = 0; i < hwbp_nhits && !(hwbp_hits[i].eip == eip && hwbp_hits[i].slot == slot); i++) {}
    if (i == hwbp_nhits && hwbp_nhits < 64) {
        hwbp_hits[i].eip = eip;
        hwbp_hits[i].slot = slot;
        int found = 0;
        const uint32_t *sp = (const uint32_t *)(uintptr_t)c->Esp;
        for (int k = 0; k < 256 && found < 4; k++) {
            uint32_t off = sp[k] - g_code_base;
            if (off < 5 || off >= g_code_size || *(uint8_t *)(uintptr_t)(sp[k] - 5) != 0xE8) continue;
            hwbp_hits[i].chain[found++] = off;
        }
        hwbp_nhits++;
        gw_log("hwbp: t=%lu slot %lu new %s %06lx, chain %06lx %06lx %06lx %06lx", (unsigned long)GetTickCount(), (unsigned long)slot,
               (hwbp_rw >> slot) & 1 ? "access" : "writer",
               (unsigned long)eip, (unsigned long)hwbp_hits[i].chain[0], (unsigned long)hwbp_hits[i].chain[1],
               (unsigned long)hwbp_hits[i].chain[2], (unsigned long)hwbp_hits[i].chain[3]);
    }
    if (i < hwbp_nhits) hwbp_hits[i].count++;
}

static LONG CALLBACK veh(EXCEPTION_POINTERS *ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code == HWBP_EXCEPTION) {
        CONTEXT *c = ep->ContextRecord;
        DWORD *dr[4] = { &c->Dr0, &c->Dr1, &c->Dr2, &c->Dr3 };
        uint32_t dr7 = 0;
        for (int i = 0; i < hwbp_n; i++) {
            *dr[i] = hwbp_addr[i];
            dr7 |= (1u << (2 * i)) | ((hwbp_rw >> i & 1 ? 3u : 1u) << (16 + 4 * i));   /* local enable, write (or read/write), 1 byte */
        }
        c->Dr7 = dr7;
        c->ContextFlags |= CONTEXT_DEBUG_REGISTERS;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_SINGLE_STEP && (ep->ContextRecord->Dr6 & 0xf)) {
        hwbp_hit(ep->ContextRecord);
        ep->ContextRecord->Dr6 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_PRIV_INSTRUCTION)
        return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT *c = ep->ContextRecord;
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->ExceptionInformation[0] == 1 &&
        watch_fault(c, ep->ExceptionRecord->ExceptionInformation[1]))
        return EXCEPTION_CONTINUE_EXECUTION;
    int n = emulate(c);
    if (n) {
        c->Eip += n;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR *info = ep->ExceptionRecord->ExceptionInformation;
        if (info[0] == 0 && info[1] >= 0x400 && info[1] < 0x500 && (n = emulate_bda_read(c, (uint32_t)info[1]))) {
            c->Eip += n;
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        gw_log("access violation: %s address %08lx", info[0] == 1 ? "write" : info[0] == 8 ? "exec" : "read",
               (unsigned long)info[1]);
    }
    dump_context(code == EXCEPTION_PRIV_INSTRUCTION ? "privileged instruction" : "fault", c);
    return EXCEPTION_CONTINUE_SEARCH;
}

void trap_install(void)
{
    uint16_t ds;
    __asm__ volatile("mov %%ds, %0" : "=r"(ds));
    g_flat_ds = ds;
    AddVectoredExceptionHandler(1, veh);
}
