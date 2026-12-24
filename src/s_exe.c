/* The hidden game: S\S.EXE of the Gene Wars CD, the quit screen's credits
 * with "Night of the Earthlings", a space shooter (Space or Enter in the
 * credits). DOS/4GW starts it as a second program after GW.EXE quits.
 *
 * gwport.exe --s-exe (started by the port's main menu rocket, a process of
 * its own) loads the player's S.EXE the way main.c loads GW.EXE: its
 * objects into a block of their own, relocated, the Watcom runtime
 * variables set as cstrt386 would, then __InitRtns and __CMain. The
 * addresses below were matched against GW.EXE's startup (the same
 * cstrt386: code + 0x826f4 from GW.EXE's, data at GW.EXE's - 0x60a4 in
 * S.EXE's object 2). No code or data of the game is part of this program. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <SDL3/SDL.h>

#include "ail_sdl.h"
#include "er.h"
#include "gwv11.h"
#include "hook.h"
#include "le.h"
#include "trap.h"

uint32_t wc_call(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx);
void gw_log(const char *fmt, ...);
void gw_fatal(const char *fmt, ...);
void hooks_install_s(void);
static void s_patch_window(uint8_t *code, uint32_t size);

#define S_PATH            "S\\S.EXE"
/* object 1: code */
#define S_CODE_InitRtns   0x2dca2
#define S_CODE_CMain      0x2dc53
#define S_CODE_saved_ds   0x1d54d
#define S_CODE_frame_limit 0x638c   /* s_frame_limit */
static uint64_t last_input_frame;   /* input_frame_s (input.c) last called */
/* object 2: data (Watcom runtime variables) */
#define S_DATA_dynend     0x56b8
#define S_DATA_curbrk     0x56bc
#define S_DATA_LpCmdLine  0x56c0
#define S_DATA_LpPgmName  0x56c4
#define S_DATA_psp        0x56c8
#define S_DATA_STACKLOW   0x56cc
#define S_DATA_STACKTOP   0x56d0
#define S_DATA_no87       0x56e8
#define S_DATA_Extender   0x56ea
#define S_DATA_ExtenderSub 0x56eb
#define S_DATA_Envptr     0x56ed
#define S_DATA_Envseg     0x56f1
#define S_DATA_osmajor    0x56f3
#define S_DATA_osminor    0x56f4
#define S_DATA_bss_end    0x16b128

static LeImage simg;

#define SD8(o)  (*(uint8_t *)le_ptr(&simg, 2, (o)))
#define SD16(o) (*(uint16_t *)le_ptr(&simg, 2, (o)))
#define SD32(o) (*(uint32_t *)le_ptr(&simg, 2, (o)))

int s_exe_main(const char *args);
int s_exe_main(const char *args)
{
    char err[256];
    size_t size = 0x200000;
    uint8_t *block = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!block) gw_fatal("S.EXE: no memory");
    if (le_load(S_PATH, &simg, block, size, err, sizeof err)) gw_fatal("Loading %s failed: %s", S_PATH, err);
    if (simg.num_objects != 3) gw_fatal("%s: %d objects, expected 3", S_PATH, simg.num_objects);
    gw_log("S.EXE loaded at %p (%u bytes, %u relocations)", simg.block, (unsigned)simg.block_size, simg.num_fixups);
    {
        extern uint32_t g_code_base, g_code_size, g_data_base, g_data_size;
        g_code_base = (uint32_t)(uintptr_t)simg.obj[0].mem;
        g_code_size = simg.obj[0].vsize;
        g_data_base = (uint32_t)(uintptr_t)simg.obj[1].mem;
        g_data_size = simg.obj[1].vsize;
    }
    extern int g_s_exe_mode;
    g_s_exe_mode = 1;
    trap_install();
    hooks_install_s();
    s_patch_window(simg.obj[0].mem, simg.obj[0].vsize);
    {
        extern void irq_init(void);
        irq_init();
    }

    ULONG_PTR lo = 0, hi = 0;
    typedef void (WINAPI * GetLimits)(PULONG_PTR, PULONG_PTR);
    GetLimits gl = (GetLimits)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetCurrentThreadStackLimits");
    if (gl) gl(&lo, &hi);
    SD32(S_DATA_STACKTOP) = (uint32_t)hi;
    SD32(S_DATA_STACKLOW) = (uint32_t)lo + 0x10000;
    uint32_t heap = ((uint32_t)(uintptr_t)le_ptr(&simg, 2, S_DATA_bss_end) + 15) & ~15u;
    SD32(S_DATA_curbrk) = heap;
    SD32(S_DATA_dynend) = heap;
    static char pgm[MAX_PATH], cmdline[512];
    GetFullPathNameA(S_PATH, sizeof pgm, pgm, NULL);
    snprintf(cmdline, sizeof cmdline, "%s%s", args && *args ? " " : "", args ? args : "");
    SD32(S_DATA_LpPgmName) = (uint32_t)(uintptr_t)pgm;
    SD32(S_DATA_LpCmdLine) = (uint32_t)(uintptr_t)cmdline;
    SD32(S_DATA_Envptr) = (uint32_t)(uintptr_t)GetEnvironmentStringsA();
    SD16(S_DATA_Envseg) = g_flat_ds;
    SD16(S_DATA_psp) = g_flat_ds;
    *(uint16_t *)le_ptr(&simg, 1, S_CODE_saved_ds) = g_flat_ds;
    SD16(S_DATA_no87) = 0;
    SD8(S_DATA_Extender) = 1;      /* Rational DOS/4G */
    SD8(S_DATA_ExtenderSub) = 0;
    SD8(S_DATA_osmajor) = 6;
    SD8(S_DATA_osminor) = 22;

    gw_log("S.EXE: running __InitRtns, command line '%s'", cmdline);
    wc_call(le_ptr(&simg, 1, S_CODE_InitRtns), 0xFF, 0, 0, 0);
    gw_log("S.EXE: running __CMain");
    wc_call(le_ptr(&simg, 1, S_CODE_CMain), 0, 0, 0, 0);
    gw_log("S.EXE: returned");
    return 0;
}

/* ------------------------------------------------------------ the screen
 * S.EXE draws with its own copy of the Bullfrog library: a VESA 640x480x8
 * mode, written through the 64 KB window at 0xA0000, banked with VBE 4F05,
 * and the palette through the DAC ports (vga.c). The port answers the VBE
 * calls (dpmi.c rm_int -> s_vbe), moves the 64 KB window to memory of its
 * own (Windows keeps 0xA0000 reserved: s_patch_window), and shows the frame in
 * EngineRewrite's window (whose state lives in GW.EXE's data, loaded but not
 * run, main.c). */
#define WIN_ADDR  0xA0000u
#define WIN_SIZE  0x10000u
#define FB_W 640
#define FB_H 480
#define FB_SIZE (16u * WIN_SIZE)   /* 1 MB of video memory */
static uint8_t *win, *fb;
static int bank = -1, vbe_mode, screen_on;
static uint64_t last_present;

static void bank_out(void)
{
    if (bank >= 0 && (uint32_t)bank * WIN_SIZE < FB_SIZE) memcpy(fb + (size_t)bank * WIN_SIZE, win, WIN_SIZE);
}
static void bank_in(int b)
{
    bank_out();
    bank = b;
    if ((uint32_t)b * WIN_SIZE < FB_SIZE) memcpy(win, fb + (size_t)b * WIN_SIZE, WIN_SIZE);
}

static uint8_t *gw_data(void)
{
    extern uint8_t gw_image[];
    return gw_image + GW_OBJ3_OFFSET;
}

/* the frame to the window, at most every 15 ms; events pumped */
void s_present(int force);
void s_present(int force)
{
    if (!screen_on) return;
    uint64_t now = SDL_GetTicks();
    if (!force && now - last_present < 15) return;
    last_present = now;
    void s_sound_tick(void);
    s_sound_tick();   /* sweeping sounds (sound.c) */
    if (now - last_input_frame >= 50) {   /* the credits: no s_frame_limit */
        void input_frame_s(void);
        input_frame_s();
        last_input_frame = now;
    }
    bank_out();
    uint8_t *phys = *(uint8_t **)(gw_data() + LBD_PHYS_SCREEN);
    if (phys) memcpy(phys, fb, FB_W * FB_H);
    /* the present waits for vsync: let the timer interrupt in meanwhile
     * (irq.c), or S.EXE polling the retrace port would never get ticks */
    extern volatile int g_irq_safe;
    g_irq_safe = 1;
    LbScreenPresent();
    g_irq_safe = 0;
    LbWindowsControl();
}

static void screen_open(void)
{
    if (screen_on) return;
    if (LbScreenSetupAnyMode(13 /* Lb_SCREEN_MODE_640_480_8 */, FB_W, FB_H, NULL) != 1)
        gw_log("S.EXE: screen setup failed");
    screen_on = 1;
    gw_log("S.EXE: 640x480 screen open");
}

/* S.EXE's VESA queries (code 0x1daa4 controller info, 0x1db68 "is mode X
 * in the list", 0x1d8c0 mode info) read the answers straight from the DOS
 * buffer at its real-mode address (segment << 4), which the port can't map
 * (dpmi.c: DOS memory lives elsewhere). They are replaced: one mode, 0x101
 * (640x480x8, 64 KB window), and its numbers go where 0x1d8c0 put them. */
#define S_VBE_GRAN   0x164692   /* data: window granularity, KB */
#define S_VBE_PITCH  0x164684   /* data: bytes per line */
#define S_VBE_W      0x164686
#define S_VBE_H      0x164688
int s_vbe_present(void);
int s_vbe_present(void) { return 1; }
int s_vbe_mode_ok(uint32_t mode);
int s_vbe_mode_ok(uint32_t mode)
{
    return (mode & 0x1ff) == 0x101;
}
int s_vbe_mode_info(uint32_t mode);
int s_vbe_mode_info(uint32_t mode)
{
    extern uint32_t g_data_base;
    uint8_t *d = (uint8_t *)(uintptr_t)g_data_base;
    (void)mode;
    *(uint16_t *)(d + S_VBE_GRAN) = 64;
    *(uint16_t *)(d + S_VBE_PITCH) = FB_W;
    *(uint16_t *)(d + S_VBE_W) = FB_W;
    *(uint16_t *)(d + S_VBE_H) = FB_H;
    return 1;
}

/* VBE: int 10h AH=4Fh, direct (rmi NULL, es:edi flat) or real-mode through
 * DPMI 0300h (rmi: the register block); 1: handled */
int s_vbe(CONTEXT *r, uint8_t *rmi);
int s_vbe(CONTEXT *r, uint8_t *rmi)
{
    extern uint32_t dos_fake_to_real(uint32_t linear);
    uint16_t es = rmi ? *(uint16_t *)(rmi + 0x22) : 0;
    uint32_t di = rmi ? r->Edi & 0xffff : r->Edi;
    uint8_t *p = rmi ? (uint8_t *)(uintptr_t)dos_fake_to_real((uint32_t)es * 16 + di)
                     : (uint8_t *)(uintptr_t)r->Edi;
    switch (r->Eax & 0xffff) {
    case 0x4F00:   /* controller info */
        if (!p) return 0;
        memset(p, 0, 256);
        memcpy(p, "VESA", 4);
        *(uint16_t *)(p + 4) = 0x0102;
        *(uint16_t *)(p + 6) = (uint16_t)(di + 0xF0); *(uint16_t *)(p + 8) = es;      /* OEM string */
        *(uint16_t *)(p + 0x0E) = (uint16_t)(di + 0xE0); *(uint16_t *)(p + 0x10) = es; /* mode list */
        *(uint16_t *)(p + 0x12) = (uint16_t)(FB_SIZE / WIN_SIZE);
        *(uint16_t *)(p + 0xE0) = 0x101;
        *(uint16_t *)(p + 0xE2) = 0xFFFF;
        memcpy(p + 0xF0, "GWPORT", 7);
        break;
    case 0x4F01: { /* mode info */
        if (!p || (r->Ecx & 0x1ff) != 0x101) { r->Eax = (r->Eax & ~0xffffu) | 0x014F; return 1; }
        memset(p, 0, 256);
        *(uint16_t *)(p + 0x00) = 0x1B;     /* supported, extra info, colour, graphics */
        p[0x02] = 7;                        /* window A: there, readable, writable */
        *(uint16_t *)(p + 0x04) = 64;       /* granularity KB */
        *(uint16_t *)(p + 0x06) = 64;       /* window size KB */
        *(uint16_t *)(p + 0x08) = 0xA000;
        *(uint16_t *)(p + 0x10) = FB_W;     /* bytes per line */
        *(uint16_t *)(p + 0x12) = FB_W;
        *(uint16_t *)(p + 0x14) = FB_H;
        p[0x16] = 8; p[0x17] = 16; p[0x18] = 1; p[0x19] = 8; p[0x1A] = 1; p[0x1B] = 4; p[0x1E] = 1;
        break;
    }
    case 0x4F02:   /* set mode */
        vbe_mode = (int)(r->Ebx & 0x1ff);
        gw_log("S.EXE: VBE mode %03x", vbe_mode);
        if (!(r->Ebx & 0x8000)) memset(fb, 0, FB_SIZE);
        bank = -1;
        bank_in(0);
        screen_open();
        break;
    case 0x4F03:
        r->Ebx = (r->Ebx & ~0xffffu) | (uint32_t)vbe_mode;
        break;
    case 0x4F05:   /* window control */
        if ((r->Ebx & 0xff00) == 0) {
            int b = (int)(r->Edx & 0xffff);
            if (b != bank) bank_in(b);
        } else
            r->Edx = (r->Edx & ~0xffffu) | (uint32_t)(bank < 0 ? 0 : bank);
        s_present(0);
        break;
    default:
        return 0;
    }
    r->Eax = (r->Eax & ~0xffffu) | 0x004F;
    return 1;
}

/* S.EXE's screen code names the window by the constants 0xA0000 (start, 21
 * places) and 0xB0000 (end, 4 places, the clip of its sprite blits), all
 * immediates in instructions of code object 1 (code 0x16bfc..0x19132 and
 * 0x1a6be..0x1a8cf). Windows has 0xA0000 reserved in every process, so the
 * immediates are rewritten to the port's window. Two more 0xA0000 are sizes
 * (640 KB, the memory library's DOS memory limit) and stay. Checked by
 * count, so a different S.EXE does not get patched blindly. */
#define S_SIZE_IMM1 0x18006   /* memory setup: first DOS block size tried */
#define S_SIZE_IMM2 0x1856c   /* block allocation: below this, DOS memory */
static void s_patch_window(uint8_t *code, uint32_t size)
{
    uint32_t base = (uint32_t)(uintptr_t)win;
    int na = 0, nb = 0;
    for (uint32_t i = 0; i + 4 <= size; i++) {
        uint32_t v;
        memcpy(&v, code + i, 4);
        if (v == WIN_ADDR && i != S_SIZE_IMM1 && i != S_SIZE_IMM2) na++;
        else if (v == WIN_ADDR + WIN_SIZE) nb++;
    }
    if (na != 21 || nb != 4)
        gw_fatal("S.EXE: unknown version (%d/%d screen addresses, expected 21/4)", na, nb);
    for (uint32_t i = 0; i + 4 <= size; i++) {
        uint32_t v;
        memcpy(&v, code + i, 4);
        if (v == WIN_ADDR && i != S_SIZE_IMM1 && i != S_SIZE_IMM2) v = base;
        else if (v == WIN_ADDR + WIN_SIZE) v = base + WIN_SIZE;
        else continue;
        memcpy(code + i, &v, 4);
        i += 3;
    }
    gw_log("S.EXE: screen window at %p", win);
}

void hooks_install_s(void)
{
    win = VirtualAlloc(NULL, WIN_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!win) gw_fatal("S.EXE: no memory for the screen window");
    fb = calloc(FB_SIZE, 1);
    if (!fb) gw_fatal("S.EXE: no memory for the screen");
    extern char wct_s_vbe_present[], wct_s_vbe_mode_ok[], wct_s_vbe_mode_info[];
    static const uint8_t vi[] = {0x53, 0x51, 0x52, 0x56, 0x55, 0x89, 0xe5};   /* 0x1daa4 */
    static const uint8_t vm[] = {0x52, 0x55, 0x89, 0xe5, 0x83, 0xec, 0x0c};   /* 0x1db68 */
    static const uint8_t vd[] = {0x53, 0x51, 0x52, 0x55, 0x89, 0xe5, 0x83};   /* 0x1d8c0 */
    hook_jump(0x1daa4, wct_s_vbe_present, vi, sizeof vi);
    hook_jump(0x1db68, wct_s_vbe_mode_ok, vm, sizeof vm);
    hook_jump(0x1d8c0, wct_s_vbe_mode_info, vd, sizeof vd);
    void mem_hooks_install_s(void);
    mem_hooks_install_s();
    void sound_hooks_install_s(void);
    sound_hooks_install_s();
    void cd_hooks_install_s(void);
    cd_hooks_install_s();   /* its music: CD track 5 (cdaudio.c) */
    extern char wct_s_frame_limit[];
    static const uint8_t fl[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55};   /* push ebx ecx edx esi edi ebp */
    hook_jump(S_CODE_frame_limit, wct_s_frame_limit, fl, sizeof fl);
}

/* The shooter's frame limiter (code 0x638c, end of every frame) waits
 * delay(16 - the frame's time), the time from clock() (0x1b1e2: DOS 2Ch,
 * 1/100 s). On DOS that clock moved 18.2 times a second, so the frame's
 * time was nearly always 0 and every frame took 16 ms more than its drawing
 * and its copy into the banked VESA window: about 30 frames/s on a Pentium
 * of its day; the port draws at once, which gives 63 (the ship moves 8
 * pixels a frame, 0x7747). The limiter is replaced by exact pacing: frames
 * GWPORT_S_FPS apart (default 45, the user's choice between 30 and the
 * limiter's own 60), timers and keys let in while it waits. */
uint32_t s_frame_limit(uint32_t a);
uint32_t s_frame_limit(uint32_t a)
{
    (void)a;
    void input_frame_s(void);
    input_frame_s();   /* key releases held for a frame (input.c) */
    last_input_frame = SDL_GetTicks();
    static uint64_t next, since;
    static uint64_t period;
    static int frames;
    if (!period) {
        const char *e = getenv("GWPORT_S_FPS");
        int fps = e ? atoi(e) : 45;
        if (fps < 10 || fps > 200) fps = 45;
        period = SDL_NS_PER_SECOND / (uint64_t)fps;
        gw_log("S.EXE: %d frames/s (GWPORT_S_FPS)", fps);
    }
    uint64_t now = SDL_GetTicksNS();
    if (!next || now > next + period) next = now;   /* started, or fell behind: no catching up */
    next += period;
    if (next > now) {
        extern volatile int g_irq_safe;
        g_irq_safe = 1;
        SDL_DelayPrecise(next - now);
        g_irq_safe = 0;
    }
    now = SDL_GetTicksNS();
    if (!since) since = now;
    if (++frames, now - since >= 60 * SDL_NS_PER_SECOND) {
        gw_log("S.EXE: %.1f frames/s", frames * 1e9 / (double)(now - since));
        since = now;
        frames = 0;
    }
    return 0;
}

/* ---------------------------------------------------------- from GW.EXE
 * The rocket in front of the moon on the main menu (input.c) starts the
 * hidden game: this program again with --s-exe, as a process of its own (its
 * own S.EXE image, memory and screen), while the main game waits hidden and
 * silent. Returns 0 if S\S.EXE isn't there. */
int s_exe_launch(void)
{
    if (GetFileAttributesA(S_PATH) == INVALID_FILE_ATTRIBUTES) {
        gw_log("rocket: %s not found", S_PATH);
        return 0;
    }
    char exe[MAX_PATH], dir[MAX_PATH], cmd[3 * MAX_PATH], oldlog[MAX_PATH];
    GetModuleFileNameA(NULL, exe, sizeof exe);
    GetCurrentDirectoryA(sizeof dir, dir);
    size_t n = strlen(dir);
    if (n && dir[n - 1] == '\\') dir[n - 1] = 0;   /* "D:\" would end in \" */
    snprintf(cmd, sizeof cmd, "\"%s\" --s-exe --game-dir \"%s\"", exe, dir);
    DWORD had = GetEnvironmentVariableA("GWPORT_LOG", oldlog, sizeof oldlog);
    SetEnvironmentVariableA("GWPORT_LOG", "gwport_s.log");
    /* a test run's scripts are for this game, not the child */
    static const char *const scripts[] = {"GWPORT_LOAD", "GWPORT_START", "GWPORT_CMDS", "GWPORT_KEYS", "GWPORT_SHOTS"};
    char *saved[5];
    for (int i = 0; i < 5; i++) {
        const char *v = getenv(scripts[i]);
        saved[i] = v ? _strdup(v) : NULL;
        SetEnvironmentVariableA(scripts[i], NULL);
    }
    STARTUPINFOA si = {sizeof si};
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi);
    SetEnvironmentVariableA("GWPORT_LOG", had && had < sizeof oldlog ? oldlog : NULL);
    for (int i = 0; i < 5; i++) {
        SetEnvironmentVariableA(scripts[i], saved[i]);
        free(saved[i]);
    }
    if (!ok) {
        gw_log("rocket: starting the hidden game failed (error %lu)", GetLastError());
        return 0;
    }
    gw_log("rocket: the hidden game started (S\\S.EXE)");
    int nw = 0;
    SDL_Window **ws = SDL_GetWindows(&nw);
    for (int i = 0; i < nw; i++) SDL_HideWindow(ws[i]);
    AILSDL_pause_output(1);
    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT)
        SDL_PumpEvents();
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    for (int i = 0; i < nw; i++) SDL_ShowWindow(ws[i]);
    if (nw) SDL_RaiseWindow(ws[0]);
    SDL_free(ws);
    AILSDL_pause_output(0);
    gw_log("rocket: the hidden game ended (exit code %lu)", code);
    return 1;
}
