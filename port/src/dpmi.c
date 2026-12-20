/* INT 31h: DPMI services that DOS/4GW provided. Memory is flat (base 0), so
 * every selector we hand out is this process's own flat data selector. */
#include "trap.h"

#include <string.h>

#define MAX_BLOCKS 256

/* Real-mode interrupt requested through DPMI 0300h. Registers are in r;
 * segment registers are in the raw RMI block (es at +0x22, ds at +0x24).
 * Returns 1 if emulated. Pointer-taking real-mode calls are added as the
 * game turns out to need them. */
int net_driver_call(int num);

static int rm_int(int num, CONTEXT *r, uint8_t *rmi)
{
    if (net_driver_call(num))   /* net.c: the network driver's interrupt */
        return 1;
    if (num == 0x21 && AX(r) == 0x6300)   /* DBCS lead-byte table: none */
        return 0;
    extern int g_s_exe_mode;
    if (g_s_exe_mode && num == 0x10 && AH(r) == 0x4F) {   /* S.EXE's VESA calls (s_exe.c) */
        int s_vbe(CONTEXT *r, uint8_t *rmi);
        return s_vbe(r, rmi);
    }
    return 0;
}

static struct { void *mem; uint32_t size; } blocks[MAX_BLOCKS];

/* Memory budget for DPMI allocations. The game probes memory by allocating
 * until it fails, so there must be a limit; this is a generous 1996 PC. */
static uint32_t MEM_BUDGET = 64u << 20;
static uint32_t mem_used;

/* S.EXE's memory library (s_exe.c) takes all there is when it sets up its
 * pools, which left its C library's heap nothing (fopen failed: "Can't read
 * config.ini!"). Once the pools are set up, there is this much more. */
void mem_budget_grow(uint32_t more) { MEM_BUDGET += more; }

/* Shared with int 21h/48h, which allocates from the same pool under DOS/4GW. */
int mem_reserve(uint32_t size)
{
    if (size > MEM_BUDGET - mem_used) return 0;
    mem_used += size;
    return 1;
}

void mem_release(uint32_t size) { mem_used -= size; }

/* Fake selectors. Windows doesn't let us create LDT descriptors, so memory
 * blocks DOS/4GW would describe with a selector get a made-up selector value
 * (LDT, RPL 3, never valid on Windows). The game mostly only asks for their
 * base address; loading one into a segment register faults and is recorded
 * as a "virtual" segment register by the trap handler. */
#define MAX_SELS 1024
#define SEL_FIRST 0x0807
static struct { uint32_t base, size; int used; } sels[MAX_SELS];

uint16_t sel_alloc(uint32_t base, uint32_t size)
{
    for (int i = 0; i < MAX_SELS; i++)
        if (!sels[i].used) {
            sels[i].used = 1;
            sels[i].base = base;
            sels[i].size = size;
            return (uint16_t)(SEL_FIRST + i * 8);
        }
    return 0;
}

static int sel_index(uint16_t sel)
{
    if (sel < SEL_FIRST || ((sel - SEL_FIRST) & 7)) return -1;
    int i = (sel - SEL_FIRST) / 8;
    return i < MAX_SELS && sels[i].used ? i : -1;
}

int sel_is_fake(uint16_t sel) { return sel_index(sel) >= 0; }

uint32_t sel_base(uint16_t sel)
{
    int i = sel_index(sel);
    return i >= 0 ? sels[i].base : 0;
}

uint32_t sel_size(uint16_t sel)
{
    int i = sel_index(sel);
    return i >= 0 ? sels[i].size : 0;
}

void sel_free(uint16_t sel)
{
    int i = sel_index(sel);
    if (i >= 0) sels[i].used = 0;
}

/* Conventional ("DOS") memory. Windows keeps no 64 KB unit free below 1 MB
 * in a 32-bit process, so real low memory can't be had. Blocks come from a
 * pool elsewhere and get made-up real-mode segments that place them at fake
 * linear addresses DOS_FAKE_BASE.. (segment << 4, as the game computes it).
 * dos_fake_to_real() translates those; the game's memory setup is wrapped to
 * apply it (mem_hooks_install). The selector's base is the real address.
 * Blocks are paragraph-granular, first fit. */
#define DOS_MAX_BLOCKS 64
#define DOS_POOL_SIZE (384u << 10)
#define DOS_FAKE_BASE 0x20000u
static uint8_t *dos_pool;
static uint32_t dos_pool_size;
static struct { uint32_t off, size; uint16_t sel; } dos_blocks[DOS_MAX_BLOCKS];
static int dos_nblocks;   /* sorted by off */

static void dos_pool_init(void)
{
    static int done;
    if (done++) return;
    dos_pool = VirtualAlloc(NULL, DOS_POOL_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    dos_pool_size = dos_pool ? DOS_POOL_SIZE : 0;
    gw_log("DOS memory: %u KB at %p (seen by the game at %05x)", dos_pool_size >> 10, dos_pool, DOS_FAKE_BASE);
}

uint32_t dos_fake_to_real(uint32_t linear)
{
    if (dos_pool && linear - DOS_FAKE_BASE < dos_pool_size)
        return (uint32_t)(uintptr_t)dos_pool + (linear - DOS_FAKE_BASE);
    return linear;
}

/* returns block index or -1 */
static int dos_alloc(uint32_t size)
{
    uint32_t off = 0;
    int i;
    for (i = 0; i <= dos_nblocks; i++) {
        uint32_t end = i < dos_nblocks ? dos_blocks[i].off : dos_pool_size;
        if (end - off >= size) break;
        if (i < dos_nblocks) off = dos_blocks[i].off + dos_blocks[i].size;
    }
    if (i > dos_nblocks || dos_nblocks == DOS_MAX_BLOCKS) return -1;
    memmove(&dos_blocks[i + 1], &dos_blocks[i], (dos_nblocks - i) * sizeof(dos_blocks[0]));
    dos_nblocks++;
    dos_blocks[i].off = off;
    dos_blocks[i].size = size;
    dos_blocks[i].sel = sel_alloc((uint32_t)(uintptr_t)dos_pool + off, size);
    memset(dos_pool + off, 0, size);
    return i;
}

static int dos_find(uint16_t sel)
{
    for (int i = 0; i < dos_nblocks; i++)
        if (dos_blocks[i].sel == sel) return i;
    return -1;
}

static void fail(CONTEXT *c, uint16_t err)
{
    set_ax(c, err);
    set_cf(c, 1);
}

int dpmi_int31(CONTEXT *c)
{
    set_cf(c, 0);
    switch (AX(c)) {
    case 0x0000: /* allocate LDT descriptors */
        set_ax(c, g_flat_ds);
        return 1;
    case 0x0001: /* free descriptor */
    case 0x0007: /* set segment base */
    case 0x0008: /* set segment limit */
    case 0x0009: /* set access rights */
        return 1;
    case 0x0003: /* selector increment */
        set_ax(c, 8);
        return 1;
    case 0x0006: { /* get segment base (flat selectors: 0) */
        uint32_t base = sel_base(BX(c));
        set_cx(c, (uint16_t)(base >> 16));
        set_dx(c, (uint16_t)base);
        return 1;
    }
    case 0x0100: { /* allocate DOS memory: BX paragraphs -> AX segment, DX selector */
        dos_pool_init();
        uint32_t size = (uint32_t)BX(c) << 4;
        int i = size ? dos_alloc(size) : -1;
        if (i < 0) {
            static unsigned refusals;
            if (refusals++ < 3)
                { gw_log("dpmi 0100: DOS memory request of %u paragraphs refused", BX(c)); if (BX(c)) gw_backtrace(c); }
            set_bx(c, 0);
            fail(c, 8);
            return 1;
        }
        static unsigned granted;
        if (granted++ < 8)
            gw_log("dpmi 0100: %u bytes of DOS memory, segment %04x", size, (DOS_FAKE_BASE + dos_blocks[i].off) >> 4);
        set_ax(c, (uint16_t)((DOS_FAKE_BASE + dos_blocks[i].off) >> 4));
        set_dx(c, dos_blocks[i].sel);
        return 1;
    }
    case 0x0101: { /* free DOS memory, selector DX */
        int i = dos_find(DX(c));
        if (i >= 0) {
            sel_free(dos_blocks[i].sel);
            memmove(&dos_blocks[i], &dos_blocks[i + 1], (dos_nblocks - i - 1) * sizeof(dos_blocks[0]));
            dos_nblocks--;
        }
        return 1;
    }
    case 0x0102: { /* resize DOS memory: selector DX to BX paragraphs (in place only) */
        int i = dos_find(DX(c));
        uint32_t size = (uint32_t)BX(c) << 4;
        uint32_t limit = i < 0 ? 0 : (i + 1 < dos_nblocks ? dos_blocks[i + 1].off : dos_pool_size) - dos_blocks[i].off;
        if (i < 0 || size > limit) {
            set_bx(c, (uint16_t)(limit >> 4));
            fail(c, 8);
            return 1;
        }
        dos_blocks[i].size = size;
        return 1;
    }
    case 0x0300: /* simulate real-mode interrupt BL with register block at ES:EDI */
    case 0x0302: {
        uint8_t *rmi = (uint8_t *)(uintptr_t)c->Edi;
        CONTEXT r;
        memset(&r, 0, sizeof(r));
        r.Edi = *(uint32_t *)(rmi + 0x00);
        r.Esi = *(uint32_t *)(rmi + 0x04);
        r.Ebp = *(uint32_t *)(rmi + 0x08);
        r.Ebx = *(uint32_t *)(rmi + 0x10);
        r.Edx = *(uint32_t *)(rmi + 0x14);
        r.Ecx = *(uint32_t *)(rmi + 0x18);
        r.Eax = *(uint32_t *)(rmi + 0x1C);
        r.EFlags = *(uint16_t *)(rmi + 0x20);
        int handled = rm_int(BL(c), &r, rmi);
        if (!handled) {
            gw_log("real-mode int %02xh ax=%04x not supported (reported as failure)", BL(c), AX(&r));
            r.EFlags |= CF_FLAG;
        }
        *(uint32_t *)(rmi + 0x00) = r.Edi;
        *(uint32_t *)(rmi + 0x04) = r.Esi;
        *(uint32_t *)(rmi + 0x10) = r.Ebx;
        *(uint32_t *)(rmi + 0x14) = r.Edx;
        *(uint32_t *)(rmi + 0x18) = r.Ecx;
        *(uint32_t *)(rmi + 0x1C) = r.Eax;
        *(uint16_t *)(rmi + 0x20) = (uint16_t)r.EFlags;
        return 1;
    }
    case 0x0A00: /* vendor API entry point (DS:ESI = vendor name): not available */
        gw_log("dpmi 0a00: vendor api '%s' refused", (const char *)(uintptr_t)c->Esi);
        fail(c, 0x8001);
        return 1;
    case 0x0400: /* DPMI version */
        set_ax(c, 0x005A);
        set_bx(c, 0x0005);
        c->Ecx = (c->Ecx & ~0xFFu) | 4;  /* 486 */
        set_dx(c, 0x0870);
        return 1;
    case 0x0500: { /* free memory info at ES:EDI */
        uint32_t *info = (uint32_t *)(uintptr_t)c->Edi;
        uint32_t avail = mem_used < MEM_BUDGET ? MEM_BUDGET - mem_used : 0;
        for (int i = 0; i < 12; i++) info[i] = 0xFFFFFFFFu;
        info[0] = avail;            /* largest free block, bytes */
        info[1] = avail / 4096;     /* max unlocked pages */
        info[2] = avail / 4096;     /* max lockable pages */
        info[3] = avail / 4096;     /* linear space pages */
        info[5] = avail / 4096;     /* free pages */
        info[6] = avail / 4096;     /* physical pages */
        return 1;
    }
    case 0x0501: { /* allocate memory block BX:CX bytes -> BX:CX linear, SI:DI handle */
        uint32_t size = (uint32_t)BX(c) << 16 | CX(c);
        int h;
        for (h = 1; h < MAX_BLOCKS && blocks[h].mem; h++) {}
        void *m = NULL;
        if (h < MAX_BLOCKS && size <= MEM_BUDGET - mem_used)
            m = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (!m) {
            static unsigned refusals;
            if (refusals++ < 3)
                gw_log("dpmi 0501: %u bytes refused (%u of %u MB in use)", size, mem_used >> 20, MEM_BUDGET >> 20);
            fail(c, 0x8013);
            return 1;
        }
        blocks[h].mem = m;
        blocks[h].size = size;
        mem_used += size;
        gw_log("dpmi 0501: %u bytes at %p (handle %d)", size, m, h);
        uint32_t a = (uint32_t)(uintptr_t)m;
        set_bx(c, (uint16_t)(a >> 16));
        set_cx(c, (uint16_t)a);
        c->Esi = (c->Esi & 0xFFFF0000u);
        set_dx(c, DX(c));
        c->Edi = (c->Edi & 0xFFFF0000u) | (uint16_t)h;
        return 1;
    }
    case 0x0502: { /* free memory block SI:DI */
        int h = (uint16_t)c->Edi;
        if (h > 0 && h < MAX_BLOCKS && blocks[h].mem) {
            VirtualFree(blocks[h].mem, 0, MEM_RELEASE);
            blocks[h].mem = NULL;
            mem_used -= blocks[h].size;
        }
        return 1;
    }
    case 0x0600: /* lock / unlock linear region: nothing to do */
    case 0x0601:
    case 0x0602:
    case 0x0603:
        return 1;
    case 0x0204: { /* get protected-mode interrupt vector -> CX:EDX */
        extern uint32_t dos_get_vector(int n);
        extern uint32_t irq_default_vector(void);
        uint16_t cs;
        __asm__ volatile("mov %%cs, %0" : "=r"(cs));
        uint32_t v = dos_get_vector(BL(c));
        c->Edx = v ? v : irq_default_vector();
        set_cx(c, cs);
        return 1;
    }
    case 0x0205: { /* set protected-mode interrupt vector BL -> CX:EDX */
        extern void dos_set_vector(int n, uint32_t addr);
        gw_log("dpmi 0205: int %02xh -> %08lx", BL(c), c->Edx);
        dos_set_vector(BL(c), c->Edx);
        return 1;
    }
    case 0x0200: /* get real-mode vector */
        set_cx(c, 0);
        set_dx(c, 0);
        return 1;
    case 0x0201: /* set real-mode vector */
        return 1;
    }
    gw_log("unhandled DPMI function %04x", AX(c));
    return 0;
}
