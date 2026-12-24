/* Gene Wars native port: loads the player's own GW.EXE (v1.1) and runs it
 * natively, emulating the DOS environment it expects. No original game
 * code or data is part of this program. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "gwv11.h"
#include "hook.h"
#include "launcher.h"
#include "patch11.h"
#include "version.h"
#include "le.h"
#include "trap.h"

uint32_t wc_call(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx);

static FILE *logf;
static LeImage img;
static HANDLE con_err;   /* stderr when it is a console: errors in red */
static WORD con_attr;

/* a log line that reports a problem (shown red in the console) */
static int is_error_line(const char *s)
{
    static const char *const w[] = {"error", "fail", "fatal", "cannot", "can't", "not found", "invalid", "unknown"};
    char low[256];
    size_t n = 0;
    for (; s[n] && n < sizeof low - 1; n++) low[n] = (char)(s[n] >= 'A' && s[n] <= 'Z' ? s[n] + 32 : s[n]);
    low[n] = 0;
    if (strstr(low, "gw.err (game's own error log)") || strstr(low, "genewars error log")) return 0;
    for (size_t i = 0; i < sizeof w / sizeof w[0]; i++)
        if (strstr(low, w[i])) return 1;
    return 0;
}

void gw_log(const char *fmt, ...)
{
    /* one write per line: stderr is unbuffered, and written piece by piece
     * (vfprintf goes character by character) a long line took tens of ms */
    char line[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    line[n] = 0;
    if (logf) {
        fwrite(line, 1, n, logf);
        fflush(logf);
    }
    if (con_err && is_error_line(line)) {
        fflush(stderr);
        SetConsoleTextAttribute(con_err, FOREGROUND_RED | FOREGROUND_INTENSITY);
        fwrite(line, 1, n, stderr);
        fflush(stderr);
        SetConsoleTextAttribute(con_err, con_attr);
    } else
        fwrite(line, 1, n, stderr);
}

/* The debug switch (launcher Options > Debug console, GWPORT_CONSOLE=1):
 * a console window (the release build has none) and the log in
 * <gwport.exe's folder>\logs\gwport_YYYYMMDD_HHMMSS.log. The logs of the
 * last 5 starts are kept: this start's as .log, the older ones zipped
 * (tar.exe, part of Windows 10 1803 and later; a log stays as it is when
 * that fails). Returns the log's path in `out`, or 0. */
static int zip_one(const char *dir, const char *name)
{
    char cmd[3 * MAX_PATH], zip[MAX_PATH];
    snprintf(zip, sizeof zip, "%.*s.zip", (int)(strlen(name) - 4), name);
    snprintf(cmd, sizeof cmd, "tar.exe -a -c -f \"%s\" \"%s\"", zip, name);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, dir, &si, &pi)) return 0;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 10000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    char full[2 * MAX_PATH];
    if (code == 0) { snprintf(full, sizeof full, "%s\\%s", dir, name); DeleteFileA(full); }
    return code == 0;
}

static int cmp_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

static int debug_log_path(char *out, size_t n)
{
    char dir[MAX_PATH], pat[MAX_PATH + 16];
    DWORD len = GetModuleFileNameA(NULL, dir, sizeof dir);
    char *sl = len ? strrchr(dir, '\\') : NULL;
    if (!sl) return 0;
    snprintf(sl, sizeof dir - (size_t)(sl - dir), "\\logs");
    CreateDirectoryA(dir, NULL);
    /* the earlier starts' logs: zipped */
    WIN32_FIND_DATAA fd;
    snprintf(pat, sizeof pat, "%s\\gwport_*.log", dir);
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do zip_one(dir, fd.cFileName); while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    /* keep the 4 newest (with this one: 5); the names sort by time */
    static char names[256][MAX_PATH];
    int k = 0;
    snprintf(pat, sizeof pat, "%s\\gwport_*.*", dir);
    h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do if (k < 256) snprintf(names[k++], MAX_PATH, "%s", fd.cFileName); while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    qsort(names, (size_t)k, sizeof names[0], cmp_names);
    for (int i = 0; i < k - 4; i++) {
        char full[2 * MAX_PATH];
        snprintf(full, sizeof full, "%s\\%.259s", dir, names[i]);
        DeleteFileA(full);
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    snprintf(out, n, "%s\\gwport_%04u%02u%02u_%02u%02u%02u.log", dir, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return 1;
}

static char console_state[96];
static void debug_console(void)
{
    if (GetConsoleWindow()) { snprintf(console_state, sizeof console_state, "the one it was started from"); return; }
    if (!AllocConsole()) {
        snprintf(console_state, sizeof console_state, "AllocConsole failed (error %lu)", GetLastError());
        return;
    }
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
    SetConsoleTitleA("Gene Wars - debug console");
    snprintf(console_state, sizeof console_state, "opened (window %p)", (void *)GetConsoleWindow());
}

void gw_fatal(const char *fmt, ...)
{
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    gw_log("FATAL: %s", msg);
    if (!getenv("GWPORT_NOBOX"))
        MessageBoxA(NULL, msg, "Gene Wars", MB_ICONERROR | MB_OK);
    ExitProcess(1);
}

void gw_exit(int code)
{
    void upnp_shutdown(void);
    upnp_shutdown();   /* the router forwarding of network play */
    gw_log("game exited with code %d", code);
    if (img.num_objects == 4)   /* GW.EXE (not S.EXE, s_exe.c) */
        gw_log("  cd path '%s' hd path '%s' flag1765b=%d",
               (char *)le_ptr(&img, 3, 0x174b1), (char *)le_ptr(&img, 3, 0x17531), *(uint8_t *)le_ptr(&img, 3, 0x1765b));
    if (logf) fclose(logf);
    ExitProcess(code);
}

static uint32_t crc32_buf(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
    }
    return ~c;
}

int check_version(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc(n);
    size_t got = b ? fread(b, 1, n, f) : 0;
    fclose(f);
    uint32_t crc = got == (size_t)n ? crc32_buf(b, n) : 0;
    free(b);
    if ((uint32_t)n == GW_V11_SIZE && crc == GW_V11_CRC32) return 0;
    gw_log("GW.EXE: size %ld crc %08x (expected %u / %08x)", n, crc, GW_V11_SIZE, GW_V11_CRC32);
    return 1;
}

#define D32(off) (*(uint32_t *)le_ptr(&img, 3, (off)))
#define D16(off) (*(uint16_t *)le_ptr(&img, 3, (off)))
#define D8(off)  (*(uint8_t *)le_ptr(&img, 3, (off)))

static void setup_runtime(int argc, char **argv)
{
    /* stack bounds of this thread, for Watcom's stack checks */
    ULONG_PTR lo = 0, hi = 0;
    typedef void (WINAPI * GetLimits)(PULONG_PTR, PULONG_PTR);
    GetLimits gl = (GetLimits)(void *)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetCurrentThreadStackLimits");
    if (gl) gl(&lo, &hi);
    D32(GW_DATA_STACKTOP) = (uint32_t)hi;
    D32(GW_DATA_STACKLOW) = (uint32_t)lo + 0x10000;

    /* heap starts after BSS, as cstrt386 sets it up */
    uint32_t heap = ((uint32_t)(uintptr_t)le_ptr(&img, 3, GW_DATA_bss_end) + 15) & ~15u;
    D32(GW_DATA_curbrk) = heap;
    D32(GW_DATA_dynend) = heap;

    /* command line: program name + arguments after our own options */
    static char pgm[MAX_PATH], cmdline[512];
    GetFullPathNameA("GW.EXE", sizeof(pgm), pgm, NULL);
    /* GENEWARS.EXE normally starts GW.EXE with "-k <address>", the address of a
     * byte where the game reports its exit state. A bare -k marks the game as
     * launched properly and leaves the address 0 (no report). */
    snprintf(cmdline, sizeof(cmdline), " -k");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game-dir") && i + 1 < argc) { i++; continue; }
        if (!strcmp(argv[i], "--launcher") || !strcmp(argv[i], "--debug")) continue;   /* ours: GW.EXE quits on them */
        strncat(cmdline, " ", sizeof(cmdline) - strlen(cmdline) - 1);
        strncat(cmdline, argv[i], sizeof(cmdline) - strlen(cmdline) - 1);
    }
    {
        void net_init(char *cmd, size_t cmdsize);
        net_init(cmdline, sizeof(cmdline));   /* GWPORT_NET: adds -i:<driver block> */
    }
    D32(GW_DATA_LpPgmName) = (uint32_t)(uintptr_t)pgm;
    D32(GW_DATA_LpCmdLine) = (uint32_t)(uintptr_t)cmdline;
    D32(GW_DATA_Envptr) = (uint32_t)(uintptr_t)GetEnvironmentStringsA();
    D16(GW_DATA_Envseg) = g_flat_ds;
    D16(GW_DATA_psp) = g_flat_ds;
    *(uint16_t *)le_ptr(&img, 1, GW_CODE_saved_ds) = g_flat_ds;
    D16(GW_DATA_no87) = 0;
    D8(GW_DATA_Extender) = 1;      /* Rational DOS/4G */
    D8(GW_DATA_ExtenderSub) = 0;
    D8(GW_DATA_osmajor) = 6;
    D8(GW_DATA_osminor) = 22;

    /* The startup CD check copies a path into the "*SCRATCH" buffer before the
     * game's memory setup has allocated it. Under DOS/4GW the NULL pointer was
     * writable memory (the real-mode interrupt table), on Windows it is not:
     * give it a buffer until the game allocates the real one. */
    static uint8_t early_scratch[0x2000];
    if (!D32(GW_DATA_scratch_ptr))
        D32(GW_DATA_scratch_ptr) = (uint32_t)(uintptr_t)early_scratch;
}

int main(int argc, char **argv)
{
    const char *game_dir = NULL;
    int force_launcher = 0, s_exe = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--game-dir") && i + 1 < argc) game_dir = argv[i + 1];
        if (!strcmp(argv[i], "--s-exe")) s_exe = 1;   /* the hidden game S\S.EXE (s_exe.c) */
        if (!strcmp(argv[i], "--launcher")) force_launcher = 1;
        if (!strcmp(argv[i], "--debug")) _putenv("GWPORT_DEBUG=1");   /* hotkeys.c: cheat mode on */
    }
    /* Started like a player would (no --game-dir): the settings come from
     * gwport.ini and the launcher shows first, unless it was turned off and
     * the folder is fine (Shift or --launcher bring it back). Test scripts
     * pass --game-dir and keep using the GWPORT_* variables alone. */
    static GwSettings settings;
    if (!game_dir) {
        launcher_load(&settings);
        int show = force_launcher || settings.show || !launcher_folder_ok(settings.game_dir) ||
                   (GetAsyncKeyState(VK_SHIFT) & 0x8000);
        if (show && !s_exe && !launcher_run(&settings)) return 0;
        launcher_apply(&settings);
        if (settings.game_dir[0]) game_dir = settings.game_dir;
    }
    if (game_dir && !SetCurrentDirectoryA(game_dir))
        gw_fatal("Cannot open game folder %s", game_dir);
    /* The game saves to save\saveN.sav but never creates the folder (the DOS
     * installer did); without it every save fails silently. */
    if (!CreateDirectoryA("SAVE", NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
        gw_log("cannot create the SAVE folder (error %lu)", GetLastError());

    /* GWPORT_WINDOW=tl|br (network tests: the game window in a corner): the
     * console in the free quarter beside it, below the top-left game and
     * above the bottom-right one */
    {
        const char *w = getenv("GWPORT_WINDOW");
        HWND con = GetConsoleWindow();
        RECT wa;
        if (con && w && (!_stricmp(w, "tl") || !_stricmp(w, "br")) && SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0)) {
            int hw = (wa.right - wa.left) / 2, hh = (wa.bottom - wa.top) / 2;
            int x = wa.left + (_stricmp(w, "tl") ? hw : 0);
            int y = wa.top + (_stricmp(w, "tl") ? 0 : hh);
            SetWindowPos(con, NULL, x, y, hw, hh, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    /* GWPORT_LOG: another log file name (a second instance on this PC, for network tests) */
    const char *log_name = getenv("GWPORT_LOG") && *getenv("GWPORT_LOG") ? getenv("GWPORT_LOG") : "gwport.log";
    static char debug_log[2 * MAX_PATH];
    const char *dc = getenv("GWPORT_CONSOLE");
    if (dc && *dc == '1') {
        debug_console();
        if (debug_log_path(debug_log, sizeof debug_log)) log_name = debug_log;
    }
    {   /* stderr on a console: errors in red (gw_log) */
        HANDLE e = GetStdHandle(STD_ERROR_HANDLE);
        DWORD mode;
        CONSOLE_SCREEN_BUFFER_INFO bi;
        if (e && e != INVALID_HANDLE_VALUE && GetConsoleMode(e, &mode) && GetConsoleScreenBufferInfo(e, &bi)) {
            con_err = e;
            con_attr = bi.wAttributes;
        }
    }
    logf = fopen(log_name, "w");
    if (log_name == debug_log) gw_log("debug console: %s; log %s", console_state, debug_log);
    gw_log("gwport %s", GWPORT_VERSION);
    game_clear_readonly(".");   /* files copied from the CD keep the flag; the saves fail on it */
    if (GetFileAttributesA("GW.EXE") == INVALID_FILE_ATTRIBUTES)
        gw_fatal("GW.EXE not found.\n\nInstall this port into your Gene Wars folder, or start it with --game-dir <folder>.");
    if (check_version("GW.EXE"))
        gw_fatal("This GW.EXE is not Gene Wars v1.1.\n\nApply the official 1.1 patch (GWP.EXE + PATCH.EXE) first.");

    char err[256];
    extern uint8_t gw_image[];
    DWORD oldprot;
    if (!VirtualProtect(gw_image, GW_IMAGE_SIZE, PAGE_EXECUTE_READWRITE, &oldprot))
        gw_fatal("VirtualProtect of the game image area failed (%lu)", GetLastError());
    if (le_load("GW.EXE", &img, gw_image, GW_IMAGE_SIZE, err, sizeof(err)))
        gw_fatal("Loading GW.EXE failed: %s", err);
    if (img.num_objects != 4 || img.obj[0].mem != gw_image + GW_OBJ1_OFFSET ||
        img.obj[1].mem != gw_image + GW_OBJ2_OFFSET || img.obj[2].mem != gw_image + GW_OBJ3_OFFSET ||
        img.obj[3].mem != gw_image + GW_OBJ4_OFFSET)
        gw_fatal("GW.EXE object layout differs from the one the port was linked for");
    gw_log("GW.EXE loaded at %p (%u bytes, %u relocations)", img.block, (unsigned)img.block_size, img.num_fixups);
    for (int i = 0; i < img.num_objects; i++)
        gw_log("  object %d: %p size %06x", i + 1, img.obj[i].mem, img.obj[i].vsize);
    if (s_exe) {
        /* the hidden game (s_exe.c): GW.EXE's image stays loaded, not run,
         * for EngineRewrite's state that lives in its data */
        int s_exe_main(const char *args);
        const char *a = getenv("GWPORT_S_ARGS");
        s_exe_main(a ? a : "");
        gw_exit(0);
    }

    {
        extern uint32_t g_code_base, g_code_size, g_data_base, g_data_size;
        g_code_base = (uint32_t)(uintptr_t)img.obj[0].mem;
        g_data_base = (uint32_t)(uintptr_t)img.obj[2].mem;
        g_data_size = img.obj[2].vsize;
        g_code_size = img.obj[0].vsize;
    }
    trap_install();
    hooks_install();
    {
        extern void irq_init(void);
        irq_init();
    }
    setup_runtime(argc, argv);

    gw_log("running __InitRtns");
    wc_call(le_ptr(&img, 1, GW_CODE_InitRtns), 0xFF, 0, 0, 0);
    gw_log("running __CMain");
    wc_call(le_ptr(&img, 1, GW_CODE_CMain), 0, 0, 0, 0);
    gw_exit(0);
    return 0;
}
