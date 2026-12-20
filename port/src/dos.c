/* INT 21h: the DOS services the Watcom C runtime and the game use, mapped to Win32. */
#include "trap.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

#define MAX_HANDLES 64

static HANDLE handles[MAX_HANDLES];
/* DATA\TEXT.DAT (the English texts: NUL-separated strings, numbered by
 * their order) is changed as it is read: the level-complete message says
 * Enter, the key's name on today's keyboards (GOALS "GUI"). Same length,
 * so no entry moves. */
static uint8_t is_text_dat[MAX_HANDLES];

static void text_dat_edit(uint8_t *p, DWORD n)
{
    static const char from[] = "LEVEL COMPLETE. PRESS RETURN", to[] = "LEVEL COMPLETE. PRESS ENTER.";
    const DWORD k = sizeof from - 1;
    for (DWORD i = 0; i + k <= n; i++)
        if (p[i] == 'L' && !memcmp(p + i, from, k)) {
            memcpy(p + i, to, k);
            gw_log("text.dat: \"%s\" -> \"%s\"", from, to);
        }
}
static uint32_t dta;                /* flat address of the Disk Transfer Area */
static HANDLE find_handle = INVALID_HANDLE_VALUE;
static uint32_t pm_vectors[256];    /* protected-mode interrupt handlers set by the game */
static uint16_t pm_vector_sel[256];

uint32_t dos_get_vector(int n) { return pm_vectors[n & 0xFF]; }
void dos_set_vector(int n, uint32_t addr) { pm_vectors[n & 0xFF] = addr; }

static void init_handles(void)
{
    static int done;
    if (done) return;
    done = 1;
    handles[0] = GetStdHandle(STD_INPUT_HANDLE);
    handles[1] = GetStdHandle(STD_OUTPUT_HANDLE);
    handles[2] = GetStdHandle(STD_ERROR_HANDLE);
    handles[3] = handles[4] = NULL;
}

static int alloc_handle(HANDLE h)
{
    for (int i = 5; i < MAX_HANDLES; i++)
        if (!handles[i]) { handles[i] = h; return i; }
    CloseHandle(h);
    return -1;
}

static void fail(CONTEXT *c, uint16_t dos_err)
{
    set_ax(c, dos_err);
    set_cf(c, 1);
}

static uint16_t win_to_dos_err(void)
{
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND: return 2;
    case ERROR_PATH_NOT_FOUND: return 3;
    case ERROR_TOO_MANY_OPEN_FILES: return 4;
    case ERROR_ACCESS_DENIED: return 5;
    case ERROR_NO_MORE_FILES: return 18;
    default: return 5;
    }
}

static const char *str(uint32_t addr) { return (const char *)(uintptr_t)addr; }

/* ---- virtual CD drive ----
 * The game is told (via config.ini) that its CD is in drive g_cd_letter, with
 * the game files in <cd>:\GAME\. Paths on that drive are mapped to:
 *   <cd>:\GAME\...  -> the game folder (current directory)
 *   <cd>:\...        -> the CD root: the game folder's parent if it looks like
 *                       a copy of the CD (has INSTALL\), else the game folder. */
extern char g_cd_letter;
static char cd_root[MAX_PATH];

static void init_cd_root(void)
{
    if (cd_root[0]) return;
    if (GetFileAttributesA("..\\INSTALL") != INVALID_FILE_ATTRIBUTES)
        GetFullPathNameA("..", sizeof(cd_root), cd_root, NULL);
    else
        GetCurrentDirectoryA(sizeof(cd_root), cd_root);
}

/* Translate a DOS path from the game to a host path. buf must be MAX_PATH. */
static const char *xlat(const char *path, char *buf)
{
    if (!path[0] || path[1] != ':' || (path[0] & ~0x20) != g_cd_letter)
        return path;
    init_cd_root();
    const char *rest = path + 2;
    while (*rest == '\\' || *rest == '/') rest++;
    if (!_strnicmp(rest, "GAME", 4) && (rest[4] == '\\' || rest[4] == '/' || !rest[4])) {
        rest += 4;
        while (*rest == '\\' || *rest == '/') rest++;
        snprintf(buf, MAX_PATH, "%s", *rest ? rest : ".");
    } else {
        snprintf(buf, MAX_PATH, "%s\\%s", cd_root, rest);
    }
    return buf;
}

/* The DOS installer copied one language's speech banks from the CD's
 * SPEECH\<LANG>\ into the installation's SPEECH\; the game asks for
 * speech\<name>.spe. Running from the CD layout, the files are found in the
 * language folder instead (ENG for "English", FRE, GER, ITA, SPA, SWE). */
static const char speech_lang[] = "ENG";

static const char *speech_path(const char *path, char *buf)
{
    if (_strnicmp(path, "speech", 6) || (path[6] != '\\' && path[6] != '/'))
        return path;
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
        return path;
    snprintf(buf, MAX_PATH, "speech\\%s\\%s", speech_lang, path + 7);
    return GetFileAttributesA(buf) != INVALID_FILE_ATTRIBUTES ? buf : path;
}

static const char *xpath(uint32_t addr)
{
    static char buf[2][MAX_PATH], sbuf[2][MAX_PATH];
    static int i;
    i ^= 1;
    return speech_path(xlat(str(addr), buf[i]), sbuf[i]);
}

/* The CD check looks for <cd>:\INSTALL\GW.ICO. Not every copy of the game
 * keeps the CD's INSTALL folder, and the file's content is never read. */
static int is_cd_marker(const char *path)
{
    return path[0] && path[1] == ':' && (path[0] & ~0x20) == g_cd_letter &&
           !_stricmp(path + 2, "\\install\\gw.ico");
}

/* the file name part of a path */
static const char *base_name(const char *p)
{
    const char *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') b = p + 1;
    return b;
}
/* s_exe.c: S.EXE runs (the hidden game). Its S.DAT (written by GW.EXE when
 * the campaign is won) unlocks the shooter; the port says it is there
 * without writing it into the game folder. */
int g_s_exe_mode;

/* ---- config.ini ----
 * The game's config.ini was written by the DOS installer. The port generates
 * its own instead, so the original installation is never modified. */
static HANDLE open_config_ini(void)
{
    char tmp[MAX_PATH], name[MAX_PATH];
    GetTempPathA(sizeof(tmp), tmp);
    GetTempFileNameA(tmp, "gwc", 0, name);
    HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (h == INVALID_HANDLE_VALUE) return h;
    char text[512];
    int n = snprintf(text, sizeof(text),
                     "CD=\"%c:\\GAME\\\"\r\n"
                     "InstallDrive=\"%c:\\GAME\\\"\r\n"
                     "Language=\"%s\"\r\n"
                     "Intro=\"Min\"\r\nAnims=\"Min\"\r\nSounds=\"Min\"\r\n"
                     "Levels=\"All\"\r\nData=\"All\"\r\n",
                     g_cd_letter, g_cd_letter, "English");
    DWORD done;
    WriteFile(h, text, n, &done, NULL);
    SetFilePointer(h, 0, NULL, FILE_BEGIN);
    return h;
}

/* an empty temporary file (S.DAT for S.EXE) */
static HANDLE open_empty_file(void)
{
    char tmp[MAX_PATH], name[MAX_PATH];
    GetTempPathA(sizeof(tmp), tmp);
    GetTempFileNameA(tmp, "gws", 0, name);
    return CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
}

static void fill_find(const WIN32_FIND_DATAA *fd)
{
    uint8_t *d = (uint8_t *)(uintptr_t)dta;
    FILETIME lt;
    WORD fdate = 0, ftime = 0;
    FileTimeToLocalFileTime(&fd->ftLastWriteTime, &lt);
    FileTimeToDosDateTime(&lt, &fdate, &ftime);
    d[0x15] = (uint8_t)fd->dwFileAttributes & 0x3F;
    memcpy(d + 0x16, &ftime, 2);
    memcpy(d + 0x18, &fdate, 2);
    uint32_t sz = fd->nFileSizeLow;
    memcpy(d + 0x1A, &sz, 4);
    const char *name = fd->cAlternateFileName[0] ? fd->cAlternateFileName : fd->cFileName;
    snprintf((char *)d + 0x1E, 13, "%.12s", name);
    CharUpperA((char *)d + 0x1E);
}

static int find_next(CONTEXT *c, int first, const char *pattern)
{
    WIN32_FIND_DATAA fd;
    for (;;) {
        BOOL ok;
        if (first) {
            if (find_handle != INVALID_HANDLE_VALUE) FindClose(find_handle);
            find_handle = FindFirstFileA(pattern, &fd);
            ok = find_handle != INVALID_HANDLE_VALUE;
            first = 0;
        } else {
            ok = find_handle != INVALID_HANDLE_VALUE && FindNextFileA(find_handle, &fd);
        }
        if (!ok) {
            fail(c, 18);
            return 1;
        }
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, ".."))
            continue;
        fill_find(&fd);
        set_cf(c, 0);
        return 1;
    }
}

int dos_int21(CONTEXT *c)
{
    static int trace = -1;
    if (trace < 0) trace = getenv("GWPORT_TRACE") != NULL;
    init_handles();
    if (trace && AH(c) != 0x30)
        gw_log("int21 ax=%04x bx=%04x cx=%04x edx=%08lx%s%s", AX(c), BX(c), CX(c), c->Edx,
               (AH(c) == 0x3D || AH(c) == 0x3C || AH(c) == 0x4E || AH(c) == 0x43) ? " " : "",
               (AH(c) == 0x3D || AH(c) == 0x3C || AH(c) == 0x4E || AH(c) == 0x43) ? str(c->Edx) : "");
    set_cf(c, 0);
    switch (AH(c)) {
    case 0x02: /* write char */
        putchar(DL(c));
        return 1;
    case 0x09: { /* write $-terminated string */
        const char *s = str(c->Edx);
        while (*s && *s != '$') putchar(*s++);
        return 1;
    }
    case 0x0E: /* select drive */
        set_al(c, 26);
        return 1;
    case 0x19: /* current drive: say C: */
        set_al(c, 2);
        return 1;
    case 0x1A: /* set DTA */
        dta = c->Edx;
        return 1;
    case 0x2F: /* get DTA */
        c->Ebx = dta;
        return 1;
    case 0x25: /* set interrupt vector (DOS/4GW: protected mode) */
        pm_vectors[AL(c)] = c->Edx;
        pm_vector_sel[AL(c)] = 0;
        gw_log("int21 25h: vector %02xh -> %08lx", AL(c), c->Edx);
        return 1;
    case 0x35: { /* get interrupt vector: unset ones point at an IRETD stub */
        extern uint32_t irq_default_vector(void);
        c->Ebx = pm_vectors[AL(c)] ? pm_vectors[AL(c)] : irq_default_vector();
        uint16_t cs;
        __asm__ volatile("mov %%cs, %0" : "=r"(cs));
        g_result_es = cs;
        return 1;
    }
        return 1;
    case 0x2A: { /* date */
        SYSTEMTIME t;
        GetLocalTime(&t);
        set_cx(c, t.wYear);
        set_dx(c, (uint16_t)(t.wMonth << 8 | t.wDay));
        set_al(c, (uint8_t)t.wDayOfWeek);
        return 1;
    }
    case 0x2C: { /* time */
        SYSTEMTIME t;
        GetLocalTime(&t);
        set_cx(c, (uint16_t)(t.wHour << 8 | t.wMinute));
        set_dx(c, (uint16_t)(t.wSecond << 8 | t.wMilliseconds / 10));
        return 1;
    }
    case 0x30: /* DOS version 6.22 */
        set_ax(c, 0x1606);
        c->Ebx &= 0xFFFF0000u;
        return 1;
    case 0x33: /* ctrl-break state */
        set_dx(c, 0);
        return 1;
    case 0x39: /* mkdir */
        if (!CreateDirectoryA(xpath(c->Edx), NULL) && GetLastError() != ERROR_ALREADY_EXISTS)
            fail(c, win_to_dos_err());
        return 1;
    case 0x3A: /* rmdir */
        if (!RemoveDirectoryA(xpath(c->Edx))) fail(c, win_to_dos_err());
        return 1;
    case 0x3B: /* chdir */
        if (!SetCurrentDirectoryA(xpath(c->Edx))) fail(c, 3);
        return 1;
    case 0x3C: /* create/truncate */
    case 0x3D: { /* open */
        const char *path = xpath(c->Edx);
        DWORD access = GENERIC_READ, disp = OPEN_EXISTING;
        if (AH(c) == 0x3C) {
            access = GENERIC_READ | GENERIC_WRITE;
            disp = CREATE_ALWAYS;
        } else if ((AL(c) & 3) == 1) {
            access = GENERIC_WRITE;
        } else if ((AL(c) & 3) == 2) {
            access = GENERIC_READ | GENERIC_WRITE;
        }
        HANDLE h;
        /* GW.EXE opens "config.ini", S.EXE "<its folder>\\config.ini" */
        if (AH(c) == 0x3D && (AL(c) & 3) == 0 && !_stricmp(base_name(path), "config.ini"))
            h = open_config_ini();
        else if (g_s_exe_mode && AH(c) == 0x3D && !_stricmp(base_name(path), "S.DAT") &&
                 GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            h = open_empty_file();   /* there: an empty file, as the shortcut makes */
        else
            h = CreateFileA(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, disp,
                            FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            gw_log("open '%s' failed", path);
            fail(c, win_to_dos_err());
            return 1;
        }
        int fd = alloc_handle(h);
        if (fd < 0) { fail(c, 4); return 1; }
        size_t pl = strlen(path);
        is_text_dat[fd] = pl >= 8 && !_stricmp(path + pl - 8, "text.dat") && (pl == 8 || path[pl - 9] == '\\' || path[pl - 9] == '/');
        set_ax(c, (uint16_t)fd);
        return 1;
    }
    case 0x3E: { /* close */
        int fd = BX(c);
        if (fd < MAX_HANDLES && handles[fd]) {
            if (fd > 4) CloseHandle(handles[fd]);
            if (fd > 4) handles[fd] = NULL;
        } else {
            fail(c, 6);
        }
        return 1;
    }
    case 0x3F: /* read */
    case 0x40: { /* write */
        int fd = BX(c);
        if (fd >= MAX_HANDLES || !handles[fd]) { fail(c, 6); return 1; }
        DWORD done = 0;
        BOOL ok;
        if (AH(c) == 0x3F)
            ok = ReadFile(handles[fd], (void *)(uintptr_t)c->Edx, c->Ecx, &done, NULL);
        else if (c->Ecx == 0 && fd > 4)
            ok = SetEndOfFile(handles[fd]);    /* DOS: zero-length write truncates */
        else
            ok = WriteFile(handles[fd], (void *)(uintptr_t)c->Edx, c->Ecx, &done, NULL);
        if (!ok) { fail(c, 5); return 1; }
        if (AH(c) == 0x3F && is_text_dat[fd])
            text_dat_edit((uint8_t *)(uintptr_t)c->Edx, done);
        c->Eax = done;
        return 1;
    }
    case 0x41: /* delete */
        if (!DeleteFileA(xpath(c->Edx))) fail(c, win_to_dos_err());
        return 1;
    case 0x42: { /* lseek */
        int fd = BX(c);
        if (fd >= MAX_HANDLES || !handles[fd]) { fail(c, 6); return 1; }
        LONG off = (LONG)((uint32_t)CX(c) << 16 | DX(c));
        DWORD pos = SetFilePointer(handles[fd], off, NULL, AL(c));
        if (pos == INVALID_SET_FILE_POINTER) { fail(c, 25); return 1; }
        set_ax(c, (uint16_t)pos);
        set_dx(c, (uint16_t)(pos >> 16));
        return 1;
    }
    case 0x43: /* get/set attributes */
        if (AL(c) == 0) {
            if (is_cd_marker(str(c->Edx))) { set_cx(c, 0x21); return 1; }
            if (g_s_exe_mode && !_stricmp(base_name(str(c->Edx)), "S.DAT")) { set_cx(c, 0x20); return 1; }
            DWORD a = GetFileAttributesA(xpath(c->Edx));
            if (a == INVALID_FILE_ATTRIBUTES) {
                gw_log("attributes of '%s' failed", xpath(c->Edx));
                fail(c, win_to_dos_err());
                return 1;
            }
            set_cx(c, (uint16_t)(a & 0x3F));
        }
        return 1;
    case 0x44: /* IOCTL */
        if (AL(c) == 0x00) {          /* get device info */
            int fd = BX(c);
            if (fd < MAX_HANDLES && handles[fd]) {
                set_dx(c, fd <= 2 ? 0x80D3 : 0x0002);  /* char device for std handles, else disk file */
            } else {
                fail(c, 6);
            }
            return 1;
        }
        if (AL(c) == 0x08) {          /* removable? no */
            set_ax(c, 1);
            return 1;
        }
        return 0;
    case 0x47: { /* getcwd for drive DL into DS:ESI (no drive letter, no leading slash) */
        char buf[MAX_PATH];
        GetCurrentDirectoryA(sizeof(buf), buf);
        const char *p = buf;
        if (p[0] && p[1] == ':') p += 2;
        if (*p == '\\') p++;
        snprintf((char *)(uintptr_t)c->Esi, 64, "%.63s", p);
        return 1;
    }
    case 0x48: { /* DOS/4GW: allocate EBX paragraphs of memory, AX = selector */
        extern int mem_reserve(uint32_t size);
        extern void mem_release(uint32_t size);
        uint32_t size = c->Ebx << 4;
        if (size == 0) size = 16;
        if (!mem_reserve(size)) {
            c->Ebx = 0;
            fail(c, 8);
            return 1;
        }
        void *m = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        uint16_t sel = m ? sel_alloc((uint32_t)(uintptr_t)m, size) : 0;
        if (!sel) {
            if (m) VirtualFree(m, 0, MEM_RELEASE);
            mem_release(size);
            c->Ebx = 0;
            fail(c, 8);
            return 1;
        }
        c->Eax = sel;
        return 1;
    }
    case 0x49: { /* free block whose selector is in ES */
        uint16_t sel = g_virtual_es;
        uint32_t base = sel_base(sel);
        if (base) {
            extern void mem_release(uint32_t size);
            extern uint32_t sel_size(uint16_t sel);
            mem_release(sel_size(sel));
            VirtualFree((void *)(uintptr_t)base, 0, MEM_RELEASE);
            sel_free(sel);
        }
        g_virtual_es = 0;
        return 1;
    }
    case 0x4A: /* resize memory block: always fine */
        return 1;
    case 0x4C: {
        extern void gw_backtrace(CONTEXT *c);
        gw_log("int 21h 4Ch: exit code %d", AL(c));
        gw_backtrace(c);   /* who quit: the game code on the stack */
        gw_exit(AL(c));
    }
        return 1;
    case 0x4E:
        return find_next(c, 1, xpath(c->Edx));
    case 0x4F:
        return find_next(c, 0, NULL);
    case 0x56: /* rename DS:EDX -> ES:EDI */
        if (!MoveFileA(xpath(c->Edx), xpath(c->Edi))) fail(c, win_to_dos_err());
        return 1;
    case 0x57: { /* file date/time */
        int fd = BX(c);
        if (fd >= MAX_HANDLES || !handles[fd]) { fail(c, 6); return 1; }
        if (AL(c) == 0) {
            FILETIME ft, lt;
            WORD d = 0, t = 0;
            GetFileTime(handles[fd], NULL, NULL, &ft);
            FileTimeToLocalFileTime(&ft, &lt);
            FileTimeToDosDateTime(&lt, &d, &t);
            set_cx(c, t);
            set_dx(c, d);
        }
        return 1;
    }
    case 0xFF: /* DOS/4G presence check (ax=ff00): say no */
        return 1;
    }
    return 0;
}
