/* The launcher: a small settings window shown when gwport.exe is started
 * like a player would (double-click, no --game-dir), or with --launcher, or
 * with Shift held. Every change is written to gwport.ini next to the
 * executable at once; START GAME returns to main(), which applies the
 * settings (launcher_apply: the GWPORT_* variables the port reads) and runs
 * the game from the chosen folder.
 *
 * Drawing: one software canvas the size of the window (a GDI DIB section:
 * shapes are written into it directly, text goes through GDI with
 * antialiased fonts), uploaded to an SDL texture each frame. The layout is
 * in 960 x 600 units scaled to the window. The window closes (and SDL's
 * video subsystem with it) before the game opens its own.
 *
 * QA: GWPORT_LAUNCHER_SHOT=prefix writes <prefix>_play.bmp, _options.bmp,
 * _changes.bmp and _help.bmp and quits (GWPORT_LAUNCHER_POINT=x,y puts the
 * pointer there in layout units, for the tooltips; GWPORT_LAUNCHER_SCROLL=n scrolls the
 * options and changes pages n units down, 9999 to the end); GWPORT_LAUNCHER_AUTO=1 presses START GAME
 * on the first frame (when the folder is ready), GWPORT_LAUNCHER_AUTO=continue presses Continue. */
#define COBJMACROS
#include <windows.h>
#include <shobjidl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <SDL3/SDL.h>

#include "launcher.h"
#include "gwlogo.h"
#include "audiowide.h"
#include "version.h"
#include "changelog.h"
#include "patch11.h"

int check_version(const char *path);   /* main.c: 0 = Gene Wars v1.1 */

/* ---- settings (gwport.ini) ---------------------------------------------- */

static const char *const view_ini[3] = {"classic", "classicwide", "modern"};
static const int speed_fps[3] = {30, 45, 60};
static const char *const videos_ini[3] = {"all", "nointro", "none"};
static const char *const scroll_ini[3] = {"slow", "medium", "fast"};
static const char *const filter_ini[5] = {"sharp", "epx", "crt", "crtpro", "guest"};
static const char *const ntsc_ini[3] = {"off", "simple", "guest"};
static const char *const panel_ini[2] = {"original", "fit"};
static const char *const controls_ini[2] = {"classic", "modern"};
static const char *const pathfind_ini[2] = {"v11", "astar"};
static const char *const group_queue_ini[2] = {"stagger", "wait"};

static void exe_dir(char *out, size_t n)
{
    char p[MAX_PATH];
    DWORD len = GetModuleFileNameA(NULL, p, sizeof p);
    char *s = len ? strrchr(p, '\\') : NULL;
    if (s) { s[1] = 0; snprintf(out, n, "%s", p); } else out[0] = 0;
}

static void ini_path(char *out, size_t n)   /* out: MAX_PATH + 16 */
{
    char d[MAX_PATH];
    exe_dir(d, sizeof d);
    if (strlen(d) + 11 > n) { out[0] = 0; return; }
    memcpy(out, d, strlen(d));
    strcpy(out + strlen(d), "gwport.ini");
}

static void trim(char *t)
{
    char *e = t + strlen(t);
    while (e > t && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    char *b = t;
    while (*b == ' ' || *b == '\t') b++;
    if (b != t) memmove(t, b, strlen(b) + 1);
}

static int pick(const char *v, const char *const *names, int n, int def)
{
    for (int i = 0; i < n; i++)
        if (!_stricmp(v, names[i])) return i;
    return def;
}

static int save_settings(const GwSettings *s);

void launcher_load(GwSettings *s)
{
    memset(s, 0, sizeof *s);   /* the defaults: the user's settings (gwport.ini of 2026-12-19) */
    s->view = VIEW_MODERN;
    s->speed = SPEED_NORMAL;
    s->videos = VIDEOS_NOINTRO;   /* user's ini: the intro films skipped, the others play */
    s->show = 1;
    s->ripples = s->waves = s->goop = 1;
    s->smooth = 1;
    s->plants = 1;
    s->pathfind = 1;     /* A* (user: the default, 2026-12-20) */
    s->group_wait = 0;   /* user's ini: stagger */
    s->vsync = 1;
    s->scroll = SCROLL_MEDIUM;
    s->fullscreen = 1;
    s->filter = 0;   /* Sharp */
    s->epx = 1;      /* with EPX */
    s->panel = 1;    /* fitted to the height */
    s->controls = 1;
    s->wasd = 1;
    s->net_port = 4545;
    s->net_internet = 0;   /* user: LOCAL by default */
    s->start_level = 1;
    s->start_brief = 1;   /* user: the briefing shows */
    s->stars = 1;
    s->helix = 1;
    /* installed into the game folder: that is the default folder */
    char d[MAX_PATH], p[MAX_PATH + 16];
    exe_dir(d, sizeof d);
    snprintf(p, sizeof p, "%sGW.EXE", d);
    if (d[0] && GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) {
        snprintf(s->game_dir, sizeof s->game_dir, "%s", d);
        size_t l = strlen(s->game_dir);
        if (l > 3 && s->game_dir[l - 1] == '\\') s->game_dir[l - 1] = 0;
    }
    char ip[MAX_PATH];
    ini_path(ip, sizeof ip);
    FILE *f = fopen(ip, "r");
    if (!f) {   /* the first start: write the defaults, so there is a gwport.ini to look at */
        save_settings(s);
        return;
    }
    char line[MAX_PATH + 64];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == ';' || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        trim(k); trim(v);
        if (!_stricmp(k, "game_dir")) { if (*v) snprintf(s->game_dir, sizeof s->game_dir, "%s", v); }   /* empty: the default (exe folder with GW.EXE) */
        else if (!_stricmp(k, "view")) s->view = pick(v, view_ini, 3, s->view);
        else if (!_stricmp(k, "fullscreen")) s->fullscreen = atoi(v) != 0;
        else if (!_stricmp(k, "speed")) {
            int fps = atoi(v);
            s->speed = fps <= 30 ? SPEED_SLOW : fps <= 45 ? SPEED_NORMAL : SPEED_FAST;
        }
        else if (!_stricmp(k, "vsync")) s->vsync = atoi(v) != 0;
        else if (!_stricmp(k, "videos")) s->videos = pick(v, videos_ini, 3, s->videos);
        else if (!_stricmp(k, "launcher")) s->show = atoi(v) != 0;
        else if (!_stricmp(k, "water_effects")) { if (!atoi(v)) s->ripples = s->waves = s->goop = 0; }   /* before v0.8.62 */
        else if (!_stricmp(k, "water_ripples")) s->ripples = atoi(v) != 0;
        else if (!_stricmp(k, "shore_waves")) s->waves = atoi(v) != 0;
        else if (!_stricmp(k, "goop_shine")) s->goop = atoi(v) != 0;
        else if (!_stricmp(k, "scroll_speed")) s->scroll = pick(v, scroll_ini, 3, s->scroll);
        else if (!_stricmp(k, "smooth_scroll")) s->smooth = atoi(v) != 0;
        else if (!_stricmp(k, "plant_balance")) s->plants = atoi(v) != 0;
        else if (!_stricmp(k, "pathfinding")) s->pathfind = pick(v, pathfind_ini, 2, s->pathfind);
        else if (!_stricmp(k, "group_queue")) s->group_wait = pick(v, group_queue_ini, 2, s->group_wait);
        else if (!_stricmp(k, "filter")) {
            s->filter = pick(v, filter_ini, 5, s->filter);
            if (s->filter == 1) { s->filter = 0; s->epx = 1; }   /* before v0.9.56 EPX was a filter */
        }
        else if (!_stricmp(k, "epx")) s->epx = atoi(v) != 0;
        else if (!_stricmp(k, "ntsc")) s->ntsc = pick(v, ntsc_ini, 3, s->ntsc);
        else if (!_stricmp(k, "panel")) s->panel = pick(v, panel_ini, 2, s->panel);
        else if (!_stricmp(k, "controls")) s->controls = pick(v, controls_ini, 2, s->controls);
        else if (!_stricmp(k, "wasd_scroll")) s->wasd = atoi(v) != 0;
        else if (!_stricmp(k, "net_address")) snprintf(s->net_address, sizeof s->net_address, "%s", v);
        else if (!_stricmp(k, "net_port")) { int p = atoi(v); if (p > 0 && p <= 65535) s->net_port = p; }
        else if (!_stricmp(k, "net_play")) s->net_internet = _stricmp(v, "local") != 0;
        else if (!_stricmp(k, "start_level")) { int l = atoi(v); if (l >= 1 && l <= 24) s->start_level = l; }
        else if (!_stricmp(k, "start_briefing")) s->start_brief = atoi(v) != 0;
        else if (!_stricmp(k, "launcher_stars")) s->stars = atoi(v) != 0;
        else if (!_stricmp(k, "launcher_size")) s->big = !_stricmp(v, "large");
        else if (!_stricmp(k, "launcher_helix")) s->helix = atoi(v) != 0;
        else if (!_stricmp(k, "debug_console")) s->debug = atoi(v) != 0;
    }
    fclose(f);
}

static int save_settings(const GwSettings *s)
{
    char ip[MAX_PATH];
    ini_path(ip, sizeof ip);
    FILE *f = fopen(ip, "w");
    if (!f) return 0;
    fprintf(f, "; GWPort settings, written by the launcher (gwport.exe without --game-dir)\n"
               "; the Gene Wars v1.1 GAME folder\n"
               "game_dir = %s\n"
               "; classic (640x480), classicwide (480 rows, screen shape), modern (map zoom)\n"
               "view = %s\n"
               "; 1 = borderless fullscreen (Alt+Enter switches while playing)\n"
               "fullscreen = %d\n"
               "; game speed in turns per second: 30 slow, 45 normal, 60 fast\n"
               "speed = %d\n"
               "; 1 = pictures wait for the display's refresh (no tearing)\n"
               "vsync = %d\n"
               "; all, nointro (skip the intro movies), none (skip every film)\n"
               "videos = %s\n"
               "; 0 = start the game directly (hold Shift or use --launcher to see this window)\n"
               "launcher = %d\n"
               "; level effects, 1 = on (only the picture changes): ripples and glints on the sea,\n"
               "; waves rolling onto the coast, a shine on GOOP (Ctrl + Numpad 1 / 2 / 3 while playing)\n"
               "water_ripples = %d\n"
               "shore_waves = %d\n"
               "goop_shine = %d\n"
               "; map scroll speed: slow, medium, fast (Ctrl + Numpad + and - change it while playing)\n"
               "scroll_speed = %s\n"
               "; 1 = smooth scrolling: in-between pictures glide the map between game turns; 0 = whole steps as v1.1\n"
               "smooth_scroll = %d\n"
               "; screen filter: sharp, crtpro, guest (graphics card), crt (without one) (Ctrl + Numpad 7 changes it while playing)\n"
               "filter = %s\n"
               "; 1 = EPX smoothing under sharp, crt or crtpro (Ctrl + Numpad 9 changes it while playing)\n"
               "epx = %d\n"
               "; NTSC colour under the filter: off, simple, guest (Ctrl + Numpad 8 changes it while playing)\n"
               "ntsc = %s\n"
               "; side panel in Modern wide: original (its size next to the map), fit (the screen's height)\n"
               "panel = %s\n"
               "; mouse on the map: classic (v1.1), modern (right click moves, left click on the ground deselects)\n"
               "controls = %s\n"
               "; 1 = W A S D scroll the map like the arrow keys\n"
               "wasd_scroll = %d\n"
               "; 1 = plants spread more slowly as the map fills up (from 256 of the 512 plants); 0 = as v1.1\n"
               "plant_balance = %d\n"
               "; how units find their way: astar (routes around water, walls and buildings), v11 (as in 1996)\n"
               "pathfinding = %s\n"
               "; Shift queue of a group: wait (each step leaves together, up to 2 s for the last member), stagger (each member goes on when it is free)\n"
               "group_queue = %s\n"
               "; network play (the Multiplay screen's fields): the host to join, the TCP port\n"
               "net_address = %s\n"
               "net_port = %d\n"
               "; internet (the host's router opens the port by UPnP) or local\n"
               "net_play = %s\n"
               "; the launcher's Play from level: the level (1..24), 1 = stop on its briefing screen\n"
               "start_level = %d\n"
               "start_briefing = %d\n"
               "; 1 = the launcher's stars drift and twinkle\n"
               "launcher_stars = %d\n"
               "; the launcher window: normal, or large (twice the size, as far as the desktop allows)\n"
               "launcher_size = %s\n"
               "; 1 = the DNA helix beside the menu turns\n"
               "launcher_helix = %d\n"
               "; 1 = a console window with the log (errors in red), and the logs of the last 5 starts in logs\\ beside gwport.exe\n"
               "debug_console = %d\n",
            s->game_dir, view_ini[s->view], s->fullscreen, speed_fps[s->speed], s->vsync, videos_ini[s->videos], s->show,
            s->ripples, s->waves, s->goop, scroll_ini[s->scroll], s->smooth, filter_ini[s->filter], s->epx, ntsc_ini[s->ntsc], panel_ini[s->panel],
            controls_ini[s->controls], s->wasd, s->plants, pathfind_ini[s->pathfind], group_queue_ini[s->group_wait], s->net_address, s->net_port, s->net_internet ? "internet" : "local",
            s->start_level, s->start_brief, s->stars, s->big ? "large" : "normal", s->helix, s->debug);
    fclose(f);
    return 1;
}

/* the Multiplay screen's address and port into gwport.ini, the rest as it is */
void launcher_save_net(const char *address, int port, int internet)
{
    GwSettings s;
    launcher_load(&s);
    snprintf(s.net_address, sizeof s.net_address, "%s", address);
    s.net_port = port;
    s.net_internet = internet;
    save_settings(&s);
}

static void put_env(const char *k, const char *v)
{
    char b[600];
    snprintf(b, sizeof b, "%s=%s", k, v);   /* an empty value removes it */
    _putenv(b);
}

void launcher_apply(const GwSettings *s)
{
    char n[16];
    put_env("GWPORT_MODE", view_ini[s->view]);
    snprintf(n, sizeof n, "%d", speed_fps[s->speed]);
    put_env("GWPORT_FPS_LIMIT", n);
    put_env("GWPORT_NOINTRO", s->videos >= VIDEOS_NOINTRO ? "1" : "");
    put_env("GWPORT_NOMOVIES", s->videos == VIDEOS_NONE ? "1" : "");
    put_env("GWPORT_FULLSCREEN", s->fullscreen ? "1" : "");
    int layers = (s->ripples ? 0x03 : 0) | (s->waves ? 0x0c : 0) | (s->goop ? 0x10 : 0);
    snprintf(n, sizeof n, "%x", layers);
    put_env("GWPORT_WATER_LAYERS", n);
    put_env("GWPORT_WATER_FX", layers ? "" : "0");
    put_env("GWPORT_VSYNC", s->vsync ? "" : "0");
    put_env("GWPORT_FILTER", filter_ini[s->filter]);
    put_env("GWPORT_EPX", s->epx ? "1" : "0");
    put_env("GWPORT_NTSC", ntsc_ini[s->ntsc]);
    put_env("GWPORT_PANEL", s->panel ? "fit" : "");
    put_env("GWPORT_PRESENT_FPS", s->smooth ? "" : "0");
    put_env("GWPORT_GLIDE", s->smooth ? "" : "0");
    put_env("GWPORT_PLANT_BALANCE", s->plants ? "" : "0");
    put_env("GWPORT_PATHFIND", pathfind_ini[s->pathfind]);
    put_env("GWPORT_GROUP_QUEUE", group_queue_ini[s->group_wait]);
    put_env("GWPORT_CONSOLE", s->debug ? "1" : "");
    put_env("GWPORT_CONTROLS", controls_ini[s->controls]);
    put_env("GWPORT_WASD", s->wasd ? "" : "0");
    snprintf(n, sizeof n, "%d", s->scroll);
    put_env("GWPORT_SCROLL_SPEED", n);
    if (s->load_slot >= 1 && s->load_slot <= 8) {   /* Continue */
        snprintf(n, sizeof n, "%d", s->load_slot);
        put_env("GWPORT_LOAD", n);
        put_env("GWPORT_NOINTRO", "1");
    }
    if (s->play_level && s->start_level >= 1 && s->start_level <= 24) {   /* Play from level (debugcmd.c start) */
        snprintf(n, sizeof n, s->start_brief ? "%d brief" : "%d", s->start_level);
        put_env("GWPORT_START", n);
        put_env("GWPORT_NOINTRO", "1");
    }
}

/* ---- the game folder ------------------------------------------------------ */

typedef struct {
    int exe;            /* 0 missing, 1 v1.1, 2 another version */
    int data, levels, sound;
    int music;          /* number of MUSIC\*.mp3 */
    int ready;
    int save_slot;      /* 1..8: the newest SAVE\saveN.sav (N = slot - 1), 0 none */
    wchar_t save_name[20];
    SYSTEMTIME save_time;   /* local time */
} FolderStatus;

static int is_dir(const char *dir, const char *sub)
{
    char p[MAX_PATH * 2];
    snprintf(p, sizeof p, "%s\\%s", dir, sub);
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void scan_folder(const char *dir, FolderStatus *st)
{
    memset(st, 0, sizeof *st);
    if (!dir[0]) return;
    char p[MAX_PATH * 2];
    snprintf(p, sizeof p, "%s\\GW.EXE", dir);
    if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) st->exe = check_version(p) ? 2 : 1;
    st->data = is_dir(dir, "DATA");
    st->levels = is_dir(dir, "LEVELS");
    st->sound = is_dir(dir, "SOUND");
    snprintf(p, sizeof p, "%s\\MUSIC\\*.mp3", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(p, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do st->music++; while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    st->ready = st->exe == 1 && st->data && st->levels && st->sound;

    /* the newest save, for Continue: the name is the 0-terminated text at
     * offset 4 of the file (what the options screen's slot list shows) */
    FILETIME best = {0};
    for (int i = 0; i < 8; i++) {
        snprintf(p, sizeof p, "%s\\SAVE\\save%d.sav", dir, i);
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!GetFileAttributesExA(p, GetFileExInfoStandard, &a) || CompareFileTime(&a.ftLastWriteTime, &best) <= 0)
            continue;
        FILE *f = fopen(p, "rb");
        unsigned char h[4 + 16];
        size_t got = f ? fread(h, 1, sizeof h, f) : 0;
        if (f) fclose(f);
        if (got < sizeof h) continue;
        best = a.ftLastWriteTime;
        st->save_slot = i + 1;
        int k = 0;
        for (; k < 16 && h[4 + k] >= 0x20 && h[4 + k] < 0x7f; k++) st->save_name[k] = h[4 + k];
        st->save_name[k] = 0;
        FILETIME loc;
        FileTimeToLocalFileTime(&best, &loc);
        FileTimeToSystemTime(&loc, &st->save_time);
    }
}

int launcher_folder_ok(const char *dir)
{
    FolderStatus st;
    scan_folder(dir, &st);
    return st.ready;
}

/* ---- canvas --------------------------------------------------------------- */

#define UW 960
#define UH 600

static struct {
    uint32_t *px, *bg;
    int w, h;
    float s;            /* canvas pixels per layout unit */
    HDC dc;
    HBITMAP bmp;
    HGDIOBJ old;
    HFONT f_sub, f_head, f_body, f_small, f_label, f_button, f_start, f_key;
} cv;

/* colours from the game's own palette (main menu and side panel; the map is
 * left out): deep-space blue-black behind the menu, the panel's purple-slate
 * metal with lavender highlights, dark insets, the cyan of its displays on
 * dark teal, and the salmon / red of the energy bar and the red button */
#define C_BG      0x08061C   /* space behind the menu (#000020 .. #000051) */
#define C_GLOW    0x2C2858   /* nebula */
#define C_SIDE0   0x3C3859   /* panel metal, lit */
#define C_SIDE1   0x2C2841   /* panel metal, shade */
#define C_LINE    0x4D4979   /* metal edge */
#define C_EDGE    0x6965A2   /* lavender highlight */
#define C_CARD    0x1C1C28   /* inset */
#define C_CARD2   0x181420
#define C_CARDHI  0x302C49
#define C_LIME    0x30F3DB   /* display cyan (the main accent) */
#define C_LIMEDK  0x387D71
#define C_LIMEHI  0x8AF7E8
#define C_SCREEN  0x003038   /* display background, dark teal */
#define C_SCREEN2 0x004D51
#define C_TEAL    0x45D3BE
#define C_BTN0    0x1F8577   /* buttons and switches: subdued display teal */
#define C_BTN1    0x175F57
#define C_BTNHI0  0x26A091   /* hovered */
#define C_BTNHI1  0x1D7268
#define C_BTNTXT  0xD8F4EF   /* label on them */
#define C_HOVER   0x8FD9CE   /* hovered or active labels */
#define C_PINK    0xC9C3E8   /* lilac, as unselected items (second strand, bullets) */
#define C_TEXT    0xC9C3E8   /* light lavender */
#define C_DIM     0x7D7992
#define C_OFF     0x4D4979
#define C_DARK    0x002428
#define C_OK      0x30F3DB
#define C_BAD     0xAA4D45   /* the red button */
#define C_AMBER   0xC9C3E8   /* section labels: lilac */
#define C_WARN    0xA6A265

static int U(float v) { return (int)lroundf(v * cv.s); }

static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t);
    int g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t);
    int bl = (int)((a & 255) * (1 - t) + (b & 255) * t);
    return (uint32_t)(r << 16 | g << 8 | bl);
}

static void blend(int x, int y, uint32_t c, float a)
{
    if (x < 0 || y < 0 || x >= cv.w || y >= cv.h || a <= 0) return;
    uint32_t *p = &cv.px[y * cv.w + x];
    *p = mix(*p, c, a);
}

/* coverage of the pixel (px, py) by a rounded rectangle (pixel coordinates) */
static float rr_cov(float px, float py, float x0, float y0, float x1, float y1, float r)
{
    float cx = px < x0 + r ? x0 + r : px > x1 - r ? x1 - r : px;
    float cy = py < y0 + r ? y0 + r : py > y1 - r ? y1 - r : py;
    float dx = px - cx, dy = py - cy;
    float d = sqrtf(dx * dx + dy * dy);
    float edge;
    if (d > 0) edge = r - d;
    else {
        float m = px - x0;
        if (x1 - px < m) m = x1 - px;
        if (py - y0 < m) m = py - y0;
        if (y1 - py < m) m = y1 - py;
        edge = m;
    }
    edge += 0.5f;
    return edge <= 0 ? 0 : edge >= 1 ? 1 : edge;
}

/* filled rounded rectangle in layout units, vertical gradient c0 -> c1 */
/* The pixels [*a, *b) of row y (its centre) that the rounded rectangle
 * covers fully (rr_cov = 1): only the pixels outside them need rr_cov. */
static int full_span(float y, float X0, float Y0, float X1, float Y1, float R, int *a, int *b)
{
    float dy = y < Y0 + R ? Y0 + R - y : y > Y1 - R ? y - (Y1 - R) : 0, w;
    if (dy == 0) {
        if (y - Y0 < 0.5f || Y1 - y < 0.5f) return 0;
        w = R - 0.5f;
    } else {
        float q = R - 0.5f;
        if (q <= 0 || dy > q) return 0;
        w = sqrtf(q * q - dy * dy);
    }
    *a = (int)ceilf(X0 + R - w - 0.5f);
    *b = (int)floorf(X1 - R + w - 0.5f) + 1;
    if (*a < 0) *a = 0;
    if (*b > cv.w) *b = cv.w;
    return *b > *a;
}

/* pixels [a, b) of row py blended with c at alpha (integer, as mix) */
static void blend_row(int py, int a, int b, uint32_t c, float alpha)
{
    if (py < 0 || py >= cv.h || a >= b) return;
    uint32_t *p = &cv.px[py * cv.w];
    if (alpha >= 1) {
        for (int x = a; x < b; x++) p[x] = c;
        return;
    }
    uint32_t k = (uint32_t)(alpha * 256 + 0.5f), j = 256 - k;
    uint32_t cr = (c >> 16 & 255) * k, cg = (c >> 8 & 255) * k, cb = (c & 255) * k;
    for (int x = a; x < b; x++) {
        uint32_t d = p[x];
        p[x] = ((d >> 16 & 255) * j + cr) >> 8 << 16 | ((d >> 8 & 255) * j + cg) >> 8 << 8 | ((d & 255) * j + cb) >> 8;
    }
}

static void rr_fill(float x, float y, float w, float h, float r, uint32_t c0, uint32_t c1, float alpha)
{
    GdiFlush();
    float X0 = x * cv.s, Y0 = y * cv.s, X1 = (x + w) * cv.s, Y1 = (y + h) * cv.s, R = r * cv.s;
    for (int py = (int)floorf(Y0); py < (int)ceilf(Y1); py++) {
        uint32_t c = mix(c0, c1, (py - Y0) / (Y1 - Y0));
        int fa = 0, fb = 0;
        if (full_span(py + 0.5f, X0, Y0, X1, Y1, R, &fa, &fb)) blend_row(py, fa, fb, c, alpha);
        else fa = fb = (int)ceilf(X1);
        for (int px = (int)floorf(X0); px < (int)ceilf(X1); px++) {
            if (px == fa) { px = fb - 1; continue; }   /* the inside, done above */
            float a = rr_cov(px + 0.5f, py + 0.5f, X0, Y0, X1, Y1, R);
            if (a > 0) blend(px, py, c, a * alpha);
        }
    }
}

/* rounded outline, t units thick */
static void rr_line(float x, float y, float w, float h, float r, float t, uint32_t c, float alpha)
{
    GdiFlush();
    float X0 = x * cv.s, Y0 = y * cv.s, X1 = (x + w) * cv.s, Y1 = (y + h) * cv.s, R = r * cv.s;
    float T = t * cv.s < 1 ? 1 : t * cv.s;
    for (int py = (int)floorf(Y0); py < (int)ceilf(Y1); py++) {
        int fa = 0, fb = 0;   /* fully inside the inner shape: nothing of the line */
        if (!full_span(py + 0.5f, X0 + T, Y0 + T, X1 - T, Y1 - T, R > T ? R - T : 0, &fa, &fb))
            fa = fb = (int)ceilf(X1);
        for (int px = (int)floorf(X0); px < (int)ceilf(X1); px++) {
            if (px == fa) { px = fb - 1; continue; }
            float a = rr_cov(px + 0.5f, py + 0.5f, X0, Y0, X1, Y1, R) -
                      rr_cov(px + 0.5f, py + 0.5f, X0 + T, Y0 + T, X1 - T, Y1 - T, R > T ? R - T : 0);
            if (a > 0) blend(px, py, c, a * alpha);
        }
    }
}

static void disc(float cx, float cy, float r, uint32_t c, float alpha)
{
    rr_fill(cx - r, cy - r, 2 * r, 2 * r, r, c, c, alpha);
}

/* The Gene Wars wordmark (src/gwlogo.h, from res/gwlogo.svg), drawn w units
 * wide at (x, y) like the intro's title card: a deep blue fill, a light cyan
 * rim with a white line inside it and a faint glow around. Each pixel takes
 * its signed distance to the outline (even-odd inside test, nearest edge). */
static void draw_logo(float x, float y, float w)
{
    GdiFlush();
    const float k = w / GWLOGO_W * cv.s;              /* logo units -> pixels */
    const float X0 = x * cv.s, Y0 = y * cv.s, glow = 3.0f * cv.s;
    const float rim = 1.1f * cv.s, line = 0.7f * cv.s;
    int px0 = (int)floorf(X0 - glow), px1 = (int)ceilf(X0 + GWLOGO_W * k + glow);
    int py0 = (int)floorf(Y0 - glow), py1 = (int)ceilf(Y0 + GWLOGO_H * k + glow);
    for (int py = py0; py < py1; py++) {
        float ly = (py + 0.5f - Y0) / k;
        float shade = (py + 0.5f - Y0) / (GWLOGO_H * k);
        uint32_t fill = mix(0x1041CF, 0x181471, shade < 0 ? 0 : shade > 1 ? 1 : shade);
        for (int px = px0; px < px1; px++) {
            float lx = (px + 0.5f - X0) / k, best = 1e9f;
            int inside = 0, start = 0;
            for (int l = 0; l < GWLOGO_LOOPS; l++) {
                int end = gwlogo_end[l];
                for (int i = start, j = end - 1; i < end; j = i++) {
                    float ax = gwlogo_pt[j][0], ay = gwlogo_pt[j][1];
                    float bx = gwlogo_pt[i][0], by = gwlogo_pt[i][1];
                    if ((ay > ly) != (by > ly) && lx < ax + (ly - ay) * (bx - ax) / (by - ay))
                        inside ^= 1;
                    float ex = bx - ax, ey = by - ay, qx = lx - ax, qy = ly - ay;
                    float t = (qx * ex + qy * ey) / (ex * ex + ey * ey + 1e-9f);
                    t = t < 0 ? 0 : t > 1 ? 1 : t;
                    float dx = qx - t * ex, dy = qy - t * ey, d = dx * dx + dy * dy;
                    if (d < best) best = d;
                }
                start = end;
            }
            float sd = sqrtf(best) * k * (inside ? 1 : -1);   /* pixels, + inside */
            if (sd < -glow) continue;
            if (sd < 0.5f) {
                float g = 1 + sd / glow;
                blend(px, py, 0x4D8ACF, 0.35f * g * g);
            }
            float cov = sd + 0.5f;
            if (cov <= 0) continue;
            cov = cov > 1 ? 1 : cov;
            float a_rim = cov - (sd - rim + 0.5f < 0 ? 0 : sd - rim + 0.5f > 1 ? 1 : sd - rim + 0.5f);
            float c = sd - rim - 0.4f * cv.s;                 /* white line centre distance */
            float a_line = line * 0.5f + 0.5f - fabsf(c - line * 0.5f);
            a_line = a_line < 0 ? 0 : a_line > 1 ? 1 : a_line;
            uint32_t col = mix(fill, 0x9EE3FF, a_rim / cov);
            col = mix(col, 0xF7F7F7, a_line * 0.9f);
            blend(px, py, col, cov);
        }
    }
}

/* ---- text ----------------------------------------------------------------- */

static HFONT font(float h, int weight, const wchar_t *face)
{
    return CreateFontW(-U(h), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, face);
}

static SIZE extent(HFONT f, const wchar_t *s)
{
    SIZE z = {0, 0};
    SelectObject(cv.dc, f);
    GetTextExtentPoint32W(cv.dc, s, (int)wcslen(s), &z);
    return z;
}

/* align: 0 left, 1 centre, 2 right of x */
static float text(HFONT f, float x, float y, uint32_t c, const wchar_t *s, int align)
{
    SIZE z = extent(f, s);
    int px = U(x) - (align == 1 ? z.cx / 2 : align == 2 ? z.cx : 0);
    SetTextColor(cv.dc, RGB((c >> 16) & 255, (c >> 8) & 255, c & 255));
    SetBkMode(cv.dc, TRANSPARENT);
    TextOutW(cv.dc, px, U(y), s, (int)wcslen(s));
    GdiFlush();
    return z.cx / cv.s;
}

/* text centred in a box */
static void text_in(HFONT f, float x, float y, float w, float h, uint32_t c, const wchar_t *s)
{
    SIZE z = extent(f, s);
    text(f, x + w / 2, y + (h - z.cy / cv.s) / 2, c, s, 1);
}

/* ---- widgets -------------------------------------------------------------- */

static struct {
    float mx, my;       /* pointer in layout units */
    int click;          /* left button pressed this frame */
    int page;           /* 0 play, 1 options, 2 changes, 3 help */
    float wheel;        /* wheel steps this frame (up > 0) */
    float scroll, scroll_max;   /* changes page, layout units */
    float oscroll, oscroll_max; /* options page */
    const wchar_t *tip;         /* tooltip to draw this frame */
    GwSettings *s;
    FolderStatus st;
    wchar_t toast[160];
    Uint64 toast_until;
    int result;         /* 0 running, 1 start, -1 quit, 2 browse */
    int lv_edit;        /* the level box takes typing */
    int lv_fresh;       /* the first digit replaces the shown level */
    char lv_buf[4];
    int rebuild_bg;     /* the backdrop changes (stars on / off) */
} ui;

static int over(float x, float y, float w, float h)
{
    return ui.mx >= x && ui.mx < x + w && ui.my >= y && ui.my < y + h;
}

enum { B_GHOST, B_PRIMARY, B_DISABLED };

static int button(float x, float y, float w, float h, const wchar_t *label, int style, HFONT f)
{
    int hot = style != B_DISABLED && over(x, y, w, h);
    if (style == B_PRIMARY) {
        if (hot) rr_fill(x - 3, y - 3, w + 6, h + 6, h / 2 + 3, C_BTN0, C_BTN0, 0.25f);
        rr_fill(x, y, w, h, h / 2, hot ? C_BTNHI0 : C_BTN0, hot ? C_BTNHI1 : C_BTN1, 1);
        text_in(f, x, y, w, h, C_BTNTXT, label);
    } else {
        rr_fill(x, y, w, h, 8, hot ? C_CARDHI : C_CARD, hot ? C_CARDHI : C_CARD, 1);
        rr_line(x, y, w, h, 8, 1.2f, style == B_DISABLED ? C_SIDE1 : hot ? C_BTNHI0 : C_LINE, 1);
        text_in(f, x, y, w, h, style == B_DISABLED ? C_DIM : hot ? C_HOVER : C_TEXT, label);
    }
    return hot && ui.click;
}

/* mutually exclusive choices in one capsule; returns the clicked index or -1 */
static int segments(float x, float y, float w, float h, const wchar_t *const *labels, int n, int cur, unsigned dis)
{
    rr_fill(x, y, w, h, h / 2, C_CARD, C_CARD, 1);
    rr_line(x, y, w, h, h / 2, 1.2f, C_LINE, 1);
    float sw = (w - 8) / n;
    int hit = -1;
    for (int i = 0; i < n; i++) {
        float sx = x + 4 + i * sw, sy = y + 4, sh = h - 8;
        int off = (dis >> i) & 1, hot = !off && over(sx, sy, sw, sh);
        if (i == cur) rr_fill(sx, sy, sw, sh, sh / 2, C_BTN0, C_BTN1, 1);
        else if (hot) rr_fill(sx, sy, sw, sh, sh / 2, C_CARDHI, C_CARDHI, 1);
        text_in(cv.f_label, sx, sy, sw, sh, i == cur ? C_BTNTXT : off ? C_OFF : hot ? C_HOVER : C_TEXT, labels[i]);
        if (hot && ui.click && i != cur) hit = i;
    }
    return hit;
}

static void toast(const wchar_t *msg)
{
    wcsncpy(ui.toast, msg, 159);
    ui.toast[159] = 0;
    ui.toast_until = SDL_GetTicks() + 3500;
}

static void changed(void)
{
    if (!save_settings(ui.s)) toast(L"Could not write gwport.ini next to gwport.exe");
}

/* ---- pieces of the window ------------------------------------------------- */

/* the static backdrop, drawn once: space as behind the main menu (a blue
 * nebula glow and a star field) and the sidebar as panel metal */
static void draw_backdrop(void)
{
    for (int y = 0; y < cv.h; y++)
        for (int x = 0; x < cv.w; x++) {
            float ux = x / cv.s, uy = y / cv.s;
            float dx = (ux - 700) / 380, dy = (uy - 200) / 260;
            float g = 1 - (dx * dx + dy * dy);
            float dx2 = (ux - 330) / 260, dy2 = (uy - 520) / 160;
            float g2 = 1 - (dx2 * dx2 + dy2 * dy2);
            uint32_t c = mix(C_BG, C_GLOW, g > 0 ? g * g * 0.7f : 0);
            cv.px[y * cv.w + x] = mix(c, 0x000051, g2 > 0 ? g2 * 0.5f : 0);
        }
    uint32_t r = 0x9E3779B9u;
    for (int i = 0; i < (ui.s && ui.s->stars ? 0 : 260); i++) {   /* stars: mostly faint, a few bright with a halo (drawn each frame when animated) */
        r = r * 1664525u + 1013904223u; float x = 236 + (r >> 8) % 724;
        r = r * 1664525u + 1013904223u; float y = (r >> 8) % UH;
        r = r * 1664525u + 1013904223u; int k = (r >> 8) % 16;
        uint32_t c = k < 3 ? 0xFFFFFF : k < 8 ? 0xA2C3DF : 0x6965A2;
        if (k == 0) disc(x, y, 2.2f, c, 0.25f);
        disc(x, y, k < 3 ? 0.9f : 0.6f, c, k < 3 ? 1 : 0.7f);
    }
    /* sidebar: panel metal with a lit edge on the left and a dark one on the right */
    rr_fill(0, 0, 232, UH, 0, C_SIDE0, C_SIDE1, 1);
    for (int i = 0; i < 70; i++) {   /* brushed streaks */
        r = r * 1664525u + 1013904223u; float y = (r >> 8) % UH;
        r = r * 1664525u + 1013904223u; float x = (r >> 8) % 200;
        rr_fill(x, y, 10 + (r >> 20) % 40, 1, 0, C_EDGE, C_EDGE, 0.10f);
    }
    rr_fill(0, 0, 2, UH, 0, C_EDGE, C_EDGE, 0.6f);
    rr_fill(229, 0, 3, UH, 0, C_CARD2, C_CARD2, 1);
    rr_fill(228, 0, 1, UH, 0, C_LINE, C_LINE, 1);
    draw_logo(18, 24, 196);
    memcpy(cv.bg, cv.px, (size_t)cv.w * cv.h * 4);
}

/* the animated stars (Options > Launcher): the backdrop's 260 stars in three
 * depths drifting slowly down-left (20 degrees) at their own speed, the far
 * ones slowest, each twinkling; the brightest are Hubble stars with four
 * diffraction spikes; now and then a shooting star. Kept right of the sidebar. */
#define STAR_X0 240.0f
#define STAR_W  720.0f
static void draw_stars(float t)
{
    static struct { float x, y, sp, ph; uint32_t c; int k; } st[260];
    static int made;
    if (!made) {
        uint32_t r = 0x9E3779B9u;
        for (int i = 0; i < 260; i++) {
            r = r * 1664525u + 1013904223u; st[i].x = (float)((r >> 8) % 720);
            r = r * 1664525u + 1013904223u; st[i].y = (float)((r >> 8) % UH);
            r = r * 1664525u + 1013904223u; int k = (r >> 8) % 16;
            st[i].k = k;
            st[i].c = k < 3 ? 0xFFFFFF : k < 8 ? 0xA2C3DF : 0x6965A2;
            st[i].sp = k < 3 ? 9.0f : k < 8 ? 5.0f : 2.5f;   /* layout units a second */
            r = r * 1664525u + 1013904223u; st[i].ph = (float)((r >> 8) % 628) / 100.0f;
        }
        made = 1;
    }
    /* the drift: 20 degrees below the horizontal, to the left */
    const float dx = -0.9397f, dy = 0.3420f;
    for (int i = 0; i < 260; i++) {
        float x = fmodf(st[i].x + dx * t * st[i].sp, STAR_W);
        if (x < 0) x += STAR_W;
        x += STAR_X0;
        float y = fmodf(st[i].y + dy * t * st[i].sp, (float)UH);
        if (y < 0) y += UH;
        float tw = 0.65f + 0.35f * sinf(t * (1.3f + (i % 7) * 0.3f) + st[i].ph);
        float edge = (x - STAR_X0) / 24.0f;   /* fade in at the sidebar's edge */
        if (edge < 1) tw *= edge;
        if (st[i].k == 0) {   /* the brightest: a Hubble star, a glow and four diffraction spikes */
            disc(x, y, 2.6f, st[i].c, 0.22f * tw);
            float len = 7 + (i % 5) * 1.5f;
            for (int d = 1; d <= (int)(len * 2); d++) {
                float o = d * 0.5f, a = (1 - o / len);
                a = a * a * 0.85f * tw;
                disc(x + o, y, 0.45f, st[i].c, a);
                disc(x - o, y, 0.45f, st[i].c, a);
                disc(x, y + o, 0.45f, st[i].c, a);
                disc(x, y - o, 0.45f, st[i].c, a);
            }
            disc(x, y, 1.2f, st[i].c, tw);
            continue;
        }
        disc(x, y, st[i].k < 3 ? 0.9f : 0.6f, st[i].c, (st[i].k < 3 ? 1 : 0.7f) * tw);
    }
    /* a shooting star every 9 s, 0.8 s long */
    float cyc = fmodf(t, 9.0f);
    if (cyc < 0.8f) {
        int n = (int)(t / 9.0f);
        uint32_t r = 2654435761u * (uint32_t)(n + 1);
        float sx = 420 + (float)((r >> 8) % 460), sy = 30 + (float)((r >> 16) % 200);
        float p = cyc / 0.8f;
        for (int j = 0; j < 14; j++) {
            float q = p - j * 0.02f;
            if (q < 0) break;
            disc(sx - q * 180, sy + q * 70, 1.1f - j * 0.06f, 0xFFFFFF, (1 - p) * (1 - j / 14.0f));
        }
    }
}

/* a turning double helix down the sidebar */
static void draw_helix(float t)
{
    const float cx = 116, y0 = 306, y1 = 524, amp = 44;
    const int n = 22;
    float step = (y1 - y0) / (n - 1);
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < n; i++) {
            float y = y0 + i * step, ph = i * 0.42f + t * 1.1f;
            float s = sinf(ph), c = cosf(ph);
            float xa = cx + amp * s, xb = cx - amp * s;
            float fade = 1 - fabsf((y - (y0 + y1) / 2) / ((y1 - y0) / 2)) * 0.6f;
            if (pass == 0) {   /* rungs */
                float l = xa < xb ? xa : xb, r = xa < xb ? xb : xa;
                if (r - l > 3) rr_fill(l, y - 1, r - l, 2, 1, C_TEAL, C_TEAL, 0.22f * fade);
            } else {           /* beads: the strand nearer the viewer last */
                int a_front = c > 0;
                int draw_a = pass == 1 ? !a_front : a_front;
                float depth = draw_a ? c : -c;   /* -1 far .. 1 near */
                float r = 3.2f + 1.6f * depth, al = (0.55f + 0.45f * depth) * fade;
                if (draw_a) disc(xa, y, r, C_LIME, al);
                else disc(xb, y, r, C_PINK, al);
            }
        }
}

static void draw_sidebar(void)
{
    text(cv.f_sub, 26, 70, C_TEAL, L"N A T I V E   P O R T", 0);
    text(cv.f_small, 214, 72, C_DIM, L"" GWPORT_VERSION, 2);
    static const wchar_t *const items[4] = {L"Play", L"Options", L"Changes", L"Help"};
    for (int i = 0; i < 4; i++) {
        float y = 112 + i * 44;
        int active = ui.page == i, hot = over(14, y, 204, 38);
        if (active) {
            rr_fill(14, y, 204, 38, 8, C_CARDHI, C_CARD, 1);
            rr_fill(14, y + 8, 4, 22, 2, C_BTNHI0, C_BTNHI0, 1);
        } else if (hot) rr_fill(14, y, 204, 38, 8, C_CARD, C_CARD, 1);
        text(cv.f_button, 32, y + 9, active || hot ? C_HOVER : C_TEXT, items[i], 0);
        if (hot && ui.click) ui.page = i;
    }
    if (button(24, 548, 184, 34, L"Quit", B_GHOST, cv.f_button)) ui.result = -1;
}

static const wchar_t *const view_names[3] = {L"Classic", L"Classic wide", L"Modern wide"};
static const wchar_t *const speed_names[3] = {L"Slow", L"Normal", L"Fast"};

/* a big button in the START style: a pill h tall (a circle when w == h), the
 * label in the start font and an optional small line under it; greyed out
 * and inert when !on */
static int big_button(float x, float y, float w, float h, const wchar_t *label, const wchar_t *sub, int on,
                      float pulse)
{
    int hot = on && over(x, y, w, h);
    float r = h / 2;
    if (on) {
        rr_fill(x - 6, y - 6, w + 12, h + 12, r + 6, C_BTN0, C_BTN0, 0.06f + 0.06f * pulse);
        if (hot) rr_fill(x - 3, y - 3, w + 6, h + 6, r + 3, C_BTN0, C_BTN0, 0.25f);
        rr_fill(x, y, w, h, r, hot ? C_BTNHI0 : C_BTN0, hot ? C_BTNHI1 : C_BTN1, 1);
    } else {
        rr_fill(x, y, w, h, r, C_CARD, C_CARD, 1);
        rr_line(x, y, w, h, r, 1.2f, C_LINE, 1);
    }
    SIZE z = extent(cv.f_start, label);
    float lh = z.cy / cv.s, ly = y + (h - lh) / 2 - (sub ? 9 : 0);
    text(cv.f_start, x + w / 2, ly, on ? C_BTNTXT : C_DIM, label, 1);
    if (sub) text(cv.f_small, x + w / 2, ly + lh + 2, on ? C_BTNTXT : C_DIM, sub, 1);
    return hot && ui.click;
}

/* the level box's typing: keep (1, clamped to 1..24) or drop (0) */
static void lv_commit(int keep)
{
    if (keep && ui.lv_buf[0]) {
        int v = atoi(ui.lv_buf);
        if (v < 1) v = 1;
        if (v > 24) v = 24;
        if (v != ui.s->start_level) { ui.s->start_level = v; changed(); }
    }
    ui.lv_edit = 0;
}

static void draw_play(void)
{
    GwSettings *s = ui.s;
    float pulse = 0.5f + 0.5f * sinf(SDL_GetTicks() / 600.0f);
    /* START (round) and Continue (the newest save, without the intro movies) */
    if (big_button(266, 30, 128, 128, L"START", NULL, ui.st.ready, pulse)) ui.result = 1;
    wchar_t sub[64];
    int can_continue = ui.st.ready && ui.st.save_slot;
    if (can_continue) {
        static const wchar_t *const mon[12] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
                                               L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
        const SYSTEMTIME *t = &ui.st.save_time;
        swprintf(sub, 64, L"%ls  ·  %d %ls %02d:%02d", ui.st.save_name[0] ? ui.st.save_name : L"(no name)",
                 t->wDay, mon[(t->wMonth + 11) % 12], t->wHour, t->wMinute);
    } else
        wcscpy(sub, ui.st.ready ? L"no saves yet" : L"");
    if (big_button(418, 30, 300, 128, L"CONTINUE", sub[0] ? sub : NULL, can_continue, pulse)) {
        s->load_slot = ui.st.save_slot;
        ui.result = 1;
    }
    if (!ui.st.ready)
        text(cv.f_body, 266, 168, C_WARN, ui.st.exe == 2 && ui.st.data && ui.st.levels
             ? L"Patch your Gene Wars to 1.1 below." : L"Choose your Gene Wars folder below.", 0);

    /* Play from level: a new game at level N, its briefing shown or skipped.
     * The level box takes typing after a click (Enter or a click elsewhere
     * keeps it, Esc drops it) */
    text(cv.f_label, 266, 196, C_AMBER, L"PLAY FROM LEVEL", 0);
    const float ry = 218;
    if (ui.lv_edit && ui.click && !over(302, ry, 44, 28)) lv_commit(1);
    if (button(266, ry, 32, 28, L"\u2212", s->start_level > 1 ? B_GHOST : B_DISABLED, cv.f_button)) {
        s->start_level--; changed();
    }
    int hot = over(302, ry, 44, 28);
    if (hot && ui.click && !ui.lv_edit) {
        ui.lv_edit = 1;
        ui.lv_fresh = 1;
        snprintf(ui.lv_buf, sizeof ui.lv_buf, "%d", s->start_level);
    }
    wchar_t lv[8];
    if (ui.lv_edit) {
        int caret = (SDL_GetTicks() / 500) % 2;
        swprintf(lv, 8, L"%hs%ls", ui.lv_buf, caret ? L"|" : L" ");
    } else
        swprintf(lv, 8, L"%d", s->start_level);
    rr_fill(302, ry, 44, 28, 8, C_SCREEN, C_SCREEN, 1);
    rr_line(302, ry, 44, 28, 8, ui.lv_edit ? 1.6f : 1, ui.lv_edit ? C_TEAL : hot ? C_BTNHI0 : C_SCREEN2, 1);
    text_in(cv.f_button, 302, ry, 44, 28, C_TEAL, lv);
    if (button(350, ry, 32, 28, L"+", s->start_level < 24 ? B_GHOST : B_DISABLED, cv.f_button)) {
        s->start_level++; changed();
    }
    static const wchar_t *const brief[2] = {L"Briefing", L"Skip briefing"};
    int c = segments(394, ry, 220, 28, brief, 2, s->start_brief ? 0 : 1, 0);
    if (c >= 0) { s->start_brief = c == 0; changed(); }
    if (button(626, ry, 92, 28, L"PLAY", ui.st.ready ? B_PRIMARY : B_DISABLED, cv.f_button)) {
        s->play_level = 1;
        ui.result = 1;
    }

    text(cv.f_label, 266, 272, C_AMBER, L"LAUNCHER", 0);
    static const wchar_t *const show[2] = {L"Show at start", L"Skip"};
    c = segments(266, 294, 452, 28, show, 2, s->show ? 0 : 1, 0);
    if (c >= 0) { s->show = c == 0; changed(); }
}

/* ---- options: a scrolling list; an option's explanation is a tooltip on its name */

#define OPT_X 260
#define OPT_Y 92
#define OPT_W 676
#define OPT_H 488

static float opt_y;        /* next row, in list coordinates */
static int opt_click;      /* clicks count only inside the list */

static void opt_header(const wchar_t *name)
{
    float y = opt_y + OPT_Y - ui.oscroll;
    if (opt_y > 0) y += 8, opt_y += 8;
    text(cv.f_label, OPT_X + 6, y + 6, C_AMBER, name, 0);
    rr_fill(OPT_X + 6, y + 26, OPT_W - 30, 1, 0, C_LINE, C_LINE, 1);
    opt_y += 34;
}

/* one option row: the name with a "?" (hover: tip), and its switch */
static int opt_row(const wchar_t *name, const wchar_t *tip, const wchar_t *const *labels, int n, int cur, unsigned dis)
{
    float y = opt_y + OPT_Y - ui.oscroll;
    opt_y += 44;
    float tw = text(cv.f_button, OPT_X + 6, y + 8, C_TEXT, name, 0);
    disc(OPT_X + 6 + tw + 14, y + 19, 8, C_CARDHI, 1);
    text_in(cv.f_small, OPT_X + 6 + tw + 6, y + 11, 16, 16, C_DIM, L"?");
    if (over(OPT_X, y + 4, tw + 32, 32) && over(OPT_X, OPT_Y, OPT_W, OPT_H)) ui.tip = tip;
    int saved = ui.click;
    ui.click = opt_click;
    int c = segments(OPT_X + 236, y + 6, OPT_W - 260, 28, labels, n, cur, dis);
    ui.click = saved;
    return c;
}

static float wrap(HFONT f, float x, float y, float w, float lh, uint32_t c, const wchar_t *s,
                  float clip0, float clip1);

static void draw_tip(void)
{
    if (!ui.tip) return;
    const float w = 380;
    float h = wrap(cv.f_small, 0, 0, w - 28, 19, 0, ui.tip, 1e9f, 1e9f) + 22;   /* measure only */
    float x = ui.mx + 16, y = ui.my + 18;
    if (x + w > UW - 8) x = UW - 8 - w;
    if (y + h > UH - 8) y = ui.my - h - 8;
    rr_fill(x + 3, y + 4, w, h, 10, 0x000000, 0x000000, 0.35f);
    rr_fill(x, y, w, h, 10, C_CARDHI, C_CARD, 0.98f);
    rr_line(x, y, w, h, 10, 1.2f, C_EDGE, 1);
    wrap(cv.f_small, x + 14, y + 11, w - 28, 19, C_TEXT, ui.tip, -1e9f, 1e9f);
}

/* the shader filters (CRT, CRT Pro, CRT Guest, NTSC) need Direct3D 12 (the game's GPU
 * renderer, sscreen.cpp); without it they are greyed out */
static int shaders_ok(void)
{
    static int ok = -1;
    if (ok < 0) {
        const char *e = getenv("GWPORT_GPU");
        ok = !(e && e[0] == '0') && SDL_GPUSupportsShaderFormats(SDL_GPU_SHADERFORMAT_DXIL, "direct3d12");
    }
    return ok;
}

static void draw_options(void)
{
    GwSettings *s = ui.s;
    text(cv.f_head, 260, 24, C_TEXT, L"Options", 0);
    text(cv.f_small, 261, 58, C_DIM, L"Saved at once in gwport.ini. Point at an option's name to see what it does.", 0);

    if (over(OPT_X, OPT_Y, OPT_W, OPT_H) && ui.wheel) ui.oscroll -= ui.wheel * 44;
    if (ui.oscroll > ui.oscroll_max) ui.oscroll = ui.oscroll_max;
    if (ui.oscroll < 0) ui.oscroll = 0;
    opt_click = ui.click && over(OPT_X, OPT_Y, OPT_W, OPT_H);
    IntersectClipRect(cv.dc, U(OPT_X), U(OPT_Y), U(OPT_X + OPT_W), U(OPT_Y + OPT_H));
    /* the rounded fills ignore the GDI clip: draw into a saved copy and put
     * back what lies outside the list afterwards */
    static uint32_t *keep;
    static size_t keep_n;
    size_t n = (size_t)cv.w * cv.h;
    if (keep_n < n) { free(keep); keep = (uint32_t *)malloc(n * 4); keep_n = keep ? n : 0; }
    if (keep) memcpy(keep, cv.px, n * 4);
    opt_y = 0;
    int c;

    opt_header(L"DISPLAY");
    c = opt_row(L"View", L"How a level is shown. Classic: 640 × 480 as in 1996, scaled to the window. "
                L"Classic wide: 480 rows at your screen's shape; the panel and the map scale together. "
                L"Modern wide: the map at 540 rows and the mouse wheel zooms it 0.5×–2×; the panel stays sharp.",
                view_names, 3, s->view, 0);
    if (c >= 0) { s->view = c; changed(); }
    static const wchar_t *const scr[2] = {L"Window", L"Fullscreen"};
    c = opt_row(L"Screen", L"Window: a window sized to fit your desktop. Fullscreen: borderless, at the desktop's "
                L"size. Alt + Enter switches while playing.", scr, 2, s->fullscreen, 0);
    if (c >= 0) { s->fullscreen = c; changed(); }
    static const wchar_t *const vs[2] = {L"Off", L"On"};
    c = opt_row(L"VSync", L"On: each picture waits for the display's refresh, so a scrolling map does not tear. "
                L"Off: pictures as soon as they are ready (a little less delay).", vs, 2, s->vsync, 0);
    if (c >= 0) { s->vsync = c; changed(); }
    static const wchar_t *const filters[4] = {L"Sharp", L"CRT", L"CRT Pro", L"CRT Guest"};
    /* v0.9.78: CRT (on the CPU) only without the GPU renderer; with it a
     * saved CRT shows as CRT Pro (sscreen.cpp does the same) */
    int shown_filter = s->filter == 1 ? 0 : s->filter;
    if (shaders_ok() && shown_filter == 2) shown_filter = 3;
    if (!shaders_ok() && shown_filter > 2) shown_filter = 2;
    c = opt_row(L"Filter", L"How the picture is shown. Sharp: square pixels with softened seams. "
                L"CRT Pro: a picture tube: glowing scanlines that "
                L"widen on bright colours, an aperture grille and a soft glow. CRT Guest: guest(r)'s "
                L"crt-guest-advanced, the shader under the CyberLab presets (beam, mask, glow, bloom). "
                L"These two run on the graphics card (Direct3D 12). CRT: simple scanlines and a colour "
                L"stripe without one, in their place (greyed out when they can run). "
                L"Ctrl + Numpad 7 changes it while playing.", filters, 4, shown_filter ? shown_filter - 1 : 0,
                shaders_ok() ? 0x2 : 0xc);
    if (c >= 0) { s->filter = c ? c + 1 : 0; changed(); }
    static const wchar_t *const epxs[2] = {L"Off", L"On"};
    c = opt_row(L"EPX", L"Rounds off the stair steps of diagonal edges, when the picture is shown at least twice "
                L"its size. Works under Sharp, CRT and CRT Pro (not CRT Guest or NTSC, which work at the "
                L"game's own size). Ctrl + Numpad 9 switches it while playing.", epxs, 2, s->epx, 0);
    if (c >= 0) { s->epx = c; changed(); }
    static const wchar_t *const ntscs[3] = {L"Off", L"Simple", L"Guest"};
    c = opt_row(L"NTSC", L"The colour of a composite TV signal, under any filter: colours bleed past edges, fine "
                L"detail shows rainbow fringes. Simple: a light version of it. Guest: the NTSC passes of "
                L"crt-guest-advanced-ntsc (with CRT Guest, its whole NTSC chain). Graphics card (Direct3D 12) "
                L"only. Ctrl + Numpad 8 changes it while playing.", ntscs, 3, s->ntsc, shaders_ok() ? 0 : 0x6);
    if (c >= 0) { s->ntsc = c; changed(); }
    static const wchar_t *const panels[2] = {L"Original", L"Fit height"};
    c = opt_row(L"Panel", L"The side panel in Modern wide. Original: its size next to the map, with a strip of map "
                L"below it. Fit height: enlarged to the screen's height (it covers a little more of the map).",
                panels, 2, s->panel, 0);
    if (c >= 0) { s->panel = c; changed(); }
    static const wchar_t *const vids[3] = {L"Play all", L"Skip intro", L"Skip all"};
    c = opt_row(L"Movies", L"Play all: the Bullfrog logo, the intro and every movie in the game. Skip intro: skips "
                L"the logo, intro and title movies; the others still play. Skip all: no movies at all.",
                vids, 3, s->videos, 0);
    if (c >= 0) { s->videos = c; changed(); }

    opt_header(L"CONTROLS");
    static const wchar_t *const ctl[2] = {L"Classic", L"Modern"};
    c = opt_row(L"RTS Controls", L"The mouse buttons on the map. Classic: as in 1996 (left click selects and moves, right "
                L"click deselects or gives an order on a thing). Modern: as in StarCraft (left click selects, "
                L"drags a box and places buildings, a left click on the ground deselects; right click moves, "
                L"or gives the order on a plant, a building or an enemy).", ctl, 2, s->controls, 0);
    if (c >= 0) { s->controls = c; changed(); }
    {
        static const wchar_t *const offon[2] = {L"Off", L"On"};
        c = opt_row(L"WASD scrolling", L"W A S D scroll the map like the arrow keys. While the cheat mode is on they do not "
                    L"scroll: the letters are cheat keys then.", offon, 2, s->wasd, 0);
        if (c >= 0) { s->wasd = c; changed(); }
    }

    opt_header(L"SPEED");
    c = opt_row(L"Game speed", L"Game ticks per second: Slow 30 for a calmer game, Normal 45 (the usual pace), Fast 60 "
                L"for a quicker one. Ctrl + Numpad 4 changes it while playing.", speed_names, 3, s->speed, 0);
    if (c >= 0) { s->speed = c; changed(); }
    static const wchar_t *const scrolls[3] = {L"Slow", L"Medium", L"Fast"};
    static const wchar_t *const onoff_s[2] = {L"Off", L"On"};
    c = opt_row(L"Scroll speed", L"How fast the map scrolls at the screen edge and with the arrow keys. Fast is the "
                L"original speed at Fast game speed, and it is the same at every game speed. Zoomed in it slows down, so the map crosses the screen as fast as at 1×. Ctrl + Numpad + and − change it while playing.", scrolls, 3, s->scroll, 0);
    if (c >= 0) { s->scroll = c; changed(); }
    c = opt_row(L"Smooth scrolling", L"In Modern wide, pictures in between the game's turns glide the map while it scrolls, "
                L"at your display's refresh rate. Off: the map moves in whole steps, once a turn, as in the original. "
                L"Nothing is blurred either way.", onoff_s, 2, s->smooth, 0);
    if (c >= 0) { s->smooth = c; changed(); }

    opt_header(L"GAMEPLAY");
    c = opt_row(L"Plant spread", L"On: plants spread more slowly as the map fills up, from half of the game's 512 plants, "
                L"and the fastest kinds slow down the most, so there is room left for your botanists. Off: as in the "
                L"original. Changes the game; all players of a network game need the same setting.", onoff_s, 2, s->plants, 0);
    if (c >= 0) { s->plants = c; changed(); }
    static const wchar_t *const paths[2] = {L"Original", L"A*"};
    c = opt_row(L"Pathfinding", L"How creatures and specialists find their way. A*: they plan a route around water, "
                L"walls and buildings before they set off, so they no longer get stuck behind a lake or in a bay. "
                L"Original: they walk straight and feel their way round what is in the way, as in 1996. In a "
                L"network game the host's setting counts.", paths, 2, s->pathfind, 0);
    if (c >= 0) { s->pathfind = c; changed(); }
    static const wchar_t *const gq[2] = {L"Stagger", L"Group wait"};
    c = opt_row(L"Group queue", L"Orders queued with Shift for a selected group. Group wait: the group sets off on "
                L"each step together, waiting up to 2 seconds for its slowest member. Stagger: each member goes on "
                L"to its next step as soon as it is free.", gq, 2, s->group_wait, 0);
    if (c >= 0) { s->group_wait = c; changed(); }

    opt_header(L"EFFECTS");
    static const wchar_t *const onoff[2] = {L"Off", L"On"};
    /* costs measured on save slot 6 at 0.5x, scrolling over land and sea
     * (1984 x 1112 canvas): the time each adds to the worst picture */
    c = opt_row(L"Water ripples", L"Ripples and drifting glints on the sea. Only the picture changes. "
                L"Cost: about 2 ms a picture, up to 10 ms zoomed out to 0.5× — turn it off if the game stutters. "
                L"Ctrl + Numpad 1 while playing.", onoff, 2, s->ripples, 0);
    if (c >= 0) { s->ripples = c; changed(); }
    c = opt_row(L"Shore waves", L"Foam lines rolling in onto the coast. Only the picture changes. "
                L"Cost: about 2 ms a picture, up to 10 ms zoomed out, more while scrolling. Ctrl + Numpad 2 while playing.",
                onoff, 2, s->waves, 0);
    if (c >= 0) { s->waves = c; changed(); }
    c = opt_row(L"GOOP shine", L"A soft shine on the GOOP specks. Only the picture changes. "
                L"Cost: up to 14 ms a picture zoomed out to 0.5× where there is much GOOP. Ctrl + Numpad 3 while playing. "
                L"Ctrl + Numpad 0 turns all three effects on and off.", onoff, 2, s->goop, 0);
    if (c >= 0) { s->goop = c; changed(); }

    opt_header(L"LAUNCHER");
    c = opt_row(L"Animated stars", L"The stars behind this window drift slowly and twinkle, like the space of the "
                L"briefing screen, with now and then a shooting star. Off: still stars.", onoff, 2, s->stars, 0);
    if (c >= 0) { s->stars = c; ui.rebuild_bg = 1; changed(); }
    c = opt_row(L"Animated helix", L"The DNA helix beside the menu turns slowly. Off: it stands still.",
                onoff, 2, s->helix, 0);
    if (c >= 0) { s->helix = c; changed(); }
    static const wchar_t *const sizes[2] = {L"Normal", L"Large"};
    c = opt_row(L"Launcher size", L"The size of this window. Normal: fitted to the desktop and Windows' display scale. "
                L"Large: twice that, as far as the desktop allows. The window opens again at the new size.",
                sizes, 2, s->big, 0);
    if (c >= 0) { s->big = c; changed(); ui.result = 5; }   /* launcher_run opens the window again */

    opt_header(L"DEBUG");
    c = opt_row(L"Debug console", L"Opens a console window beside the game that shows its log as it plays, errors in "
                L"red. The logs of the last 5 starts are kept in the logs folder next to gwport.exe: the newest as "
                L"a .log file, the older ones zipped. For reporting a problem.", onoff, 2, s->debug, 0);
    if (c >= 0) { s->debug = c; changed(); }

    SelectClipRgn(cv.dc, NULL);
    if (keep) {   /* restore everything outside the list rectangle */
        int x0 = U(OPT_X), y0 = U(OPT_Y), x1 = U(OPT_X + OPT_W), y1 = U(OPT_Y + OPT_H);
        for (int y = 0; y < cv.h; y++) {
            if (y >= y0 && y < y1) {
                if (x0 > 0) memcpy(cv.px + (size_t)y * cv.w, keep + (size_t)y * cv.w, (size_t)x0 * 4);
                if (x1 < cv.w) memcpy(cv.px + (size_t)y * cv.w + x1, keep + (size_t)y * cv.w + x1, (size_t)(cv.w - x1) * 4);
            } else
                memcpy(cv.px + (size_t)y * cv.w, keep + (size_t)y * cv.w, (size_t)cv.w * 4);
        }
    }
    float total = opt_y + 8;
    ui.oscroll_max = total > OPT_H ? total - OPT_H : 0;
    if (ui.oscroll_max > 0) {   /* scroll bar */
        float th = OPT_H * OPT_H / total, ty = OPT_Y + (OPT_H - th) * ui.oscroll / ui.oscroll_max;
        rr_fill(OPT_X + OPT_W - 6, OPT_Y, 4, OPT_H, 2, C_CARD2, C_CARD2, 1);
        rr_fill(OPT_X + OPT_W - 6, ty, 4, th, 2, C_EDGE, C_EDGE, 1);
    }
}

/* the keys while playing */
static void draw_help(void)
{
    text(cv.f_head, 260, 24, C_TEXT, L"Help", 0);
    text(cv.f_small, 261, 58, C_DIM, L"Keys while playing, besides the game's own. Hold Ctrl for the numpad keys.", 0);
    rr_fill(260, 92, 676, 420, 12, C_CARD, C_CARD2, 0.94f);
    rr_line(260, 92, 676, 420, 12, 1.5f, C_LINE, 1);
    static const wchar_t *const keys[][2] = {
        {L"Ctrl + Num 7 / 8 / 9", L"filter / NTSC colour / EPX (picture)"},
        {L"Ctrl + Num 4", L"game speed: slow, normal, fast"},
        {L"Ctrl + Num 5 (hold)", L"turbo: up to 4 times the game speed"},
        {L"Ctrl + Num +  /  −", L"scroll speed: slow, medium, fast (in a level)"},
        {L"Ctrl + Num 0", L"all water and GOOP effects on or off"},
        {L"Ctrl + Num 1 / 2 / 3", L"water ripples / shore waves / GOOP shine"},
        {L"Ctrl + Num /", L"cheat mode (SALMONAXE) off"},
        {L"W A S D", L"scroll the map (option; not in the cheat mode)"},
        {L"Letters", L"engineer's buildings: E F X G R V U L H C O B I N"},
        {L"Space", L"gene buildings: make the creature shown"},
        {L"Mouse wheel", L"zoom the map (Modern wide); over the panel: its lists"},
        {L"Alt + Enter", L"fullscreen or window"},
        {L"Scroll Lock", L"free or catch the mouse"}};
    for (int i = 0; i < (int)(sizeof keys / sizeof keys[0]); i++) {
        float y = 104 + i * 28;   /* 15 rows fit the card */
        rr_fill(284, y + 9, 6, 6, 3, C_PINK, C_PINK, 1);
        text(cv.f_key, 300, y, C_LIME, keys[i][0], 0);
        text(cv.f_body, 500, y + 1, C_TEXT, keys[i][1], 0);
    }
    text(cv.f_small, 262, 528, C_DIM, L"Hold Shift while starting gwport.exe to open this window when it is set to start directly.", 0);
}

static void draw_folder(void)
{
    rr_fill(260, 470, 676, 112, 12, C_CARD, C_CARD2, 0.95f);
    rr_line(260, 470, 676, 112, 12, 1.5f, C_LINE, 1);
    text(cv.f_label, 280, 484, C_AMBER, L"GENE WARS FOLDER", 0);

    wchar_t w[MAX_PATH + 4];
    if (ui.s->game_dir[0]) MultiByteToWideChar(CP_ACP, 0, ui.s->game_dir, -1, w, MAX_PATH);
    else wcscpy(w, L"not chosen yet");
    const wchar_t *p = w;
    static wchar_t cut[MAX_PATH + 8];
    if (extent(cv.f_body, p).cx / cv.s > 480) {   /* keep the end of a long path */
        while (wcslen(p) > 4) {
            p++;
            swprintf(cut, MAX_PATH + 8, L"…%ls", p);
            if (extent(cv.f_body, cut).cx / cv.s <= 480) break;
        }
        p = cut;
    }
    text(cv.f_body, 280, 506, ui.s->game_dir[0] ? C_TEXT : C_DIM, p, 0);
    if (button(796, 488, 124, 36, L"Browse…", B_GHOST, cv.f_button)) ui.result = 2;
    /* GW.EXE is there but not v1.1: the official patch, applied by patch11.c */
    if (ui.st.exe == 2 && button(796, 532, 124, 34, L"Patch to 1.1…", B_PRIMARY, cv.f_button)) ui.result = 3;

    struct { const wchar_t *name; int state; } it[5] = {   /* 0 bad, 1 ok, 2 warn */
        {ui.st.exe == 2 ? L"GW.EXE is not v1.1" : L"GW.EXE v1.1", ui.st.exe == 1},
        {L"DATA", ui.st.data}, {L"LEVELS", ui.st.levels}, {L"SOUND", ui.st.sound},
        {ui.st.music ? L"MUSIC" : L"no MUSIC", ui.st.music ? 1 : 2}};
    float x = 282;
    for (int i = 0; i < 5; i++) {
        uint32_t col = it[i].state == 1 ? C_OK : it[i].state == 2 ? C_WARN : C_BAD;
        if (!ui.s->game_dir[0]) col = C_DIM;
        disc(x + 4, 555, 4, col, 1);
        x += 14 + text(cv.f_small, x + 14, 546, col, it[i].name, 0) + 20;
    }
}

/* word-wrapped text w units wide, lines lh apart; returns the height used.
 * Only lines inside [clip0, clip1) are drawn. */
static float wrap(HFONT f, float x, float y, float w, float lh, uint32_t c, const wchar_t *s,
                  float clip0, float clip1)
{
    wchar_t line[512] = L"", cand[512];
    float h = 0;
    const wchar_t *p = s;
    while (*p) {
        while (*p == L' ') p++;
        const wchar_t *q = p;
        while (*q && *q != L' ') q++;
        if (q == p) break;
        swprintf(cand, 512, line[0] ? L"%ls %.*ls" : L"%ls%.*ls", line, (int)(q - p), p);
        if (line[0] && extent(f, cand).cx / cv.s > w) {
            if (y + h + lh > clip0 && y + h < clip1) text(f, x, y + h, c, line, 0);
            h += lh;
            swprintf(line, 512, L"%.*ls", (int)(q - p), p);
        } else wcscpy(line, cand);
        p = q;
    }
    if (line[0]) {
        if (y + h + lh > clip0 && y + h < clip1) text(f, x, y + h, c, line, 0);
        h += lh;
    }
    return h;
}

/* the short changelog (res/changelog_short.md, built in), scrolled with the mouse wheel */
static void draw_changes(void)
{
    text(cv.f_head, 260, 24, C_TEXT, L"What's new", 0);
    text(cv.f_small, 261, 58, C_DIM, L"Changes by version, newest first. The mouse wheel scrolls.", 0);
    const float X = 260, Y = 90, W = 676, H = 490, top = Y + 10, bot = Y + H - 10;
    rr_fill(X, Y, W, H, 12, C_CARD, C_CARD2, 0.92f);
    rr_line(X, Y, W, H, 12, 1, C_LINE, 1);

    if (over(X, Y, W, H) && ui.wheel) ui.scroll -= ui.wheel * 48;
    if (ui.scroll > ui.scroll_max) ui.scroll = ui.scroll_max;
    if (ui.scroll < 0) ui.scroll = 0;

    IntersectClipRect(cv.dc, U(X + 1), U(top), U(X + W - 1), U(bot));
    float y = top + 6 - ui.scroll, y0 = y;
    for (size_t i = 0; i < sizeof changelog / sizeof changelog[0]; i++) {
        const wchar_t *t = changelog[i].text;
        switch (changelog[i].kind) {
        case 'H':
            if (i) y += 14;
            if (y + 26 > top && y < bot) text(cv.f_button, X + 24, y, C_HOVER, t, 0);
            y += 28;
            break;
        case 'B':
            if (y + 12 > top && y + 8 < bot) disc(X + 30, y + 10, 2.4f, C_PINK, 1);
            y += wrap(cv.f_small, X + 42, y, W - 84, 20, C_TEXT, t, top, bot) + 3;
            break;
        default:
            y += wrap(cv.f_small, X + 24, y, W - 64, 20, C_DIM, t, top, bot) + 6;
        }
    }
    SelectClipRgn(cv.dc, NULL);
    float total = y - y0 + 12, view = bot - top;
    ui.scroll_max = total > view ? total - view : 0;
    if (ui.scroll_max > 0) {   /* scroll bar */
        float th = view * view / total, ty = top + (view - th) * ui.scroll / ui.scroll_max;
        rr_fill(X + W - 12, top, 4, view, 2, C_CARD2, C_CARD2, 1);
        rr_fill(X + W - 12, ty, 4, th, 2, C_EDGE, C_EDGE, 1);
    }
}

static void draw_toast(void)
{
    if (!ui.toast[0] || SDL_GetTicks() > ui.toast_until) return;
    float w = extent(cv.f_body, ui.toast).cx / cv.s + 40;
    rr_fill(598 - w / 2, 434, w, 30, 15, C_SCREEN2, C_SCREEN, 0.97f);
    text_in(cv.f_body, 598 - w / 2, 434, w, 30, C_LIME, ui.toast);
}

static void draw(void)
{
    if (ui.rebuild_bg) { ui.rebuild_bg = 0; draw_backdrop(); }
    memcpy(cv.px, cv.bg, (size_t)cv.w * cv.h * 4);
    if (ui.s->stars) draw_stars(SDL_GetTicks() / 1000.0f);
    draw_helix(ui.s->helix ? SDL_GetTicks() / 1000.0f : 0);   /* Animated helix off: it stands still */
    draw_sidebar();
    ui.tip = NULL;
    if (ui.page == 1) draw_options();
    else if (ui.page == 2) draw_changes();
    else if (ui.page == 3) draw_help();
    else {
        draw_play();
        draw_folder();   /* the game folder only on the Play page */
    }
    draw_toast();
    draw_tip();
    GdiFlush();
}

/* ---- folder picker -------------------------------------------------------- */

static void browse(SDL_Window *win)
{
    HWND owner = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog *dlg = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                   (void **)&dlg))) {
        DWORD opt = 0;
        IFileOpenDialog_GetOptions(dlg, &opt);
        IFileOpenDialog_SetOptions(dlg, opt | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        IFileOpenDialog_SetTitle(dlg, L"Choose your Gene Wars v1.1 folder (the GAME folder with GW.EXE)");
        if (ui.s->game_dir[0]) {
            wchar_t w[MAX_PATH];
            IShellItem *start = NULL;
            MultiByteToWideChar(CP_ACP, 0, ui.s->game_dir, -1, w, MAX_PATH);
            if (SUCCEEDED(SHCreateItemFromParsingName(w, NULL, &IID_IShellItem, (void **)&start))) {
                IFileOpenDialog_SetFolder(dlg, start);
                IShellItem_Release(start);
            }
        }
        IShellItem *it = NULL;
        if (SUCCEEDED(IFileOpenDialog_Show(dlg, owner)) && SUCCEEDED(IFileOpenDialog_GetResult(dlg, &it))) {
            PWSTR wp = NULL;
            if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &wp))) {
                char p[MAX_PATH];
                if (WideCharToMultiByte(CP_ACP, 0, wp, -1, p, sizeof p, NULL, NULL)) {
                    /* the CD or install root picked: take its GAME folder */
                    char g[MAX_PATH + 8];
                    snprintf(g, sizeof g, "%s\\GAME", p);
                    if (!launcher_folder_ok(p) && launcher_folder_ok(g) && strlen(g) < MAX_PATH)
                        snprintf(p, sizeof p, "%s", g);
                    snprintf(ui.s->game_dir, sizeof ui.s->game_dir, "%s", p);
                    game_clear_readonly(ui.s->game_dir);   /* files copied from the CD */
                    scan_folder(ui.s->game_dir, &ui.st);
                    changed();
                    toast(ui.st.ready ? L"Folder saved" :
                          ui.st.exe == 2 ? L"That GW.EXE is not v1.1: apply the official 1.1 patch" :
                                           L"That folder is not a Gene Wars GAME folder");
                }
                CoTaskMemFree(wp);
            }
            IShellItem_Release(it);
        }
        IFileOpenDialog_Release(dlg);
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

/* the official 1.1 patch (Gwp.exe, gwpatch1.exe or a zip with it), applied to the game folder */
static void pick_patch(SDL_Window *win)
{
    HWND owner = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog *dlg = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog,
                                   (void **)&dlg))) {
        static const COMDLG_FILTERSPEC types[2] = {
            {L"Gene Wars 1.1 patch (Gwp.exe, gwpatch1.exe, .zip)", L"*.exe;*.zip"}, {L"All files", L"*.*"}};
        DWORD opt = 0;
        IFileOpenDialog_GetOptions(dlg, &opt);
        IFileOpenDialog_SetOptions(dlg, opt | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        IFileOpenDialog_SetFileTypes(dlg, 2, types);
        IFileOpenDialog_SetTitle(dlg, L"Choose the official Gene Wars 1.1 patch (Gwp.exe, gwpatch1.exe or its zip)");
        IShellItem *it = NULL;
        if (SUCCEEDED(IFileOpenDialog_Show(dlg, owner)) && SUCCEEDED(IFileOpenDialog_GetResult(dlg, &it))) {
            PWSTR wp = NULL;
            if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &wp))) {
                char msg[160];
                patch11_apply(ui.s->game_dir, wp, msg, sizeof msg);
                scan_folder(ui.s->game_dir, &ui.st);
                wchar_t w[160];
                MultiByteToWideChar(CP_ACP, 0, msg, -1, w, 160);
                toast(w);
                ui.toast_until = SDL_GetTicks() + 6000;
                CoTaskMemFree(wp);
            }
            IShellItem_Release(it);
        }
        IFileOpenDialog_Release(dlg);
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

/* ---- window --------------------------------------------------------------- */

static void save_shot(const char *prefix, const char *name)
{
    char p[MAX_PATH];
    snprintf(p, sizeof p, "%s_%s.bmp", prefix, name);
    SDL_Surface *sf = SDL_CreateSurfaceFrom(cv.w, cv.h, SDL_PIXELFORMAT_XRGB8888, cv.px, cv.w * 4);
    if (sf) { SDL_SaveBMP(sf, p); SDL_DestroySurface(sf); }
}

static int run_window(GwSettings *s, int page, float oscroll, float oscroll_max)
{
    memset(&ui, 0, sizeof ui);
    ui.page = page;
    ui.oscroll = oscroll;
    ui.oscroll_max = oscroll_max;   /* in units: the same in the new window */
    ui.s = s;
    ui.rebuild_bg = 1;   /* the stars as set */
    scan_folder(s->game_dir, &ui.st);
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return 1;   /* no window: start with the saved settings */

    /* 960 x 600 units at half the largest scale that fits 85% of the desktop
     * (a quarter of that area), but at least Windows' display scale (the
     * process is per-monitor DPI aware: SDL3), in quarter steps, at least 1;
     * Large (launcher_size): twice that, up to the largest that fits */
    float k = 1;
    SDL_DisplayID disp = SDL_GetPrimaryDisplay();
    const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(disp);
    if (dm) {
        float fit = floorf(SDL_min(dm->w * 0.85f / UW, dm->h * 0.85f / UH) * 4) / 4;
        float dpi = SDL_GetDisplayContentScale(disp);
        k = floorf(SDL_min(SDL_max(fit / 2, dpi), fit) * 4) / 4;
        if (s->big) k = SDL_min(k * 2, fit);
        if (k < 1) k = 1;
    }
    SDL_Window *win = SDL_CreateWindow("Gene Wars", (int)(UW * k), (int)(UH * k), 0);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, NULL) : NULL;
    int pw = 0, ph = 0;
    if (win) SDL_GetWindowSizeInPixels(win, &pw, &ph);
    SDL_Texture *tex = ren && pw > 0 ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                                        pw, ph) : NULL;
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = pw;
    bi.bmiHeader.biHeight = -ph;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    cv.dc = tex ? CreateCompatibleDC(NULL) : NULL;
    cv.bmp = cv.dc ? CreateDIBSection(cv.dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    cv.bg = cv.bmp ? malloc((size_t)pw * ph * 4) : NULL;
    if (!cv.bg) {
        if (cv.bmp) DeleteObject(cv.bmp);
        if (cv.dc) DeleteDC(cv.dc);
        if (tex) SDL_DestroyTexture(tex);
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return 1;
    }
    /* vsync paces the frames (the stars, the helix and the glow move every frame);
     * without it the loop waits up to 15 ms for input */
    int vsync = SDL_SetRenderVSync(ren, 1);
    cv.px = bits;
    cv.w = pw;
    cv.h = ph;
    cv.s = (float)pw / UW;
    cv.old = SelectObject(cv.dc, cv.bmp);
    /* the titles, labels and buttons in Audiowide (SIL OFL, close to the
     * briefing screen's lettering), from the exe for this process only;
     * the body text stays Segoe UI */
    DWORD nf = 0;
    AddFontMemResourceEx((void *)audiowide_ttf, sizeof audiowide_ttf, NULL, &nf);
    const wchar_t *tf = nf ? L"Audiowide" : L"Bahnschrift";
    cv.f_sub = font(11, FW_NORMAL, L"Segoe UI");
    cv.f_head = font(26 * 0.9f, FW_BOLD, tf);
    cv.f_body = font(15, FW_NORMAL, L"Segoe UI");
    cv.f_small = font(13, FW_NORMAL, L"Segoe UI");
    cv.f_label = font(13 * 0.9f, FW_BOLD, tf);
    cv.f_button = font(16 * 0.9f, FW_BOLD, tf);
    cv.f_start = font(30 * 0.9f, FW_BOLD, tf);
    cv.f_key = font(16 * 0.9f, FW_BOLD, tf);
    draw_backdrop();

    const char *shot = getenv("GWPORT_LAUNCHER_SHOT");
    const char *point = getenv("GWPORT_LAUNCHER_POINT");   /* QA: "x,y" pointer for the shots (tooltips) */
    if (point) sscanf(point, "%f,%f", &ui.mx, &ui.my);
    const char *sc = getenv("GWPORT_LAUNCHER_SCROLL");   /* QA: scroll the options and changes pages for the shots */
    int autostart = getenv("GWPORT_LAUNCHER_AUTO") != NULL;
    float density = SDL_GetWindowPixelDensity(win);
    if (density <= 0) density = 1;
    /* GWPORT_LAUNCHER_FPS=1: frames a second and the draw time, every 2 s, to launcher_fps.log */
    const char *fps_env = getenv("GWPORT_LAUNCHER_FPS");
    FILE *fps_log = fps_env && *fps_env == '1' ? fopen("launcher_fps.log", "a") : NULL;
    if (fps_log) fprintf(fps_log, "window %d x %d pixels (scale %.2f)\n", pw, ph, cv.s);
    uint64_t fps_t0 = SDL_GetTicksNS(), fps_draw = 0, fps_up = 0;
    int fps_n = 0;
    while (!ui.result) {
        SDL_Event ev;
        ui.click = 0;
        ui.wheel = 0;
        if (!vsync) SDL_WaitEventTimeout(NULL, 15);
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                ui.result = -1;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                ui.mx = ev.motion.x * density / cv.s;
                ui.my = ev.motion.y * density / cv.s;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    ui.mx = ev.button.x * density / cv.s;
                    ui.my = ev.button.y * density / cv.s;
                    ui.click = 1;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                ui.wheel += ev.wheel.y;
                break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                ui.mx = ui.my = -1;
                break;
            case SDL_EVENT_KEY_DOWN:
                if (ui.lv_edit) {   /* the level box */
                    SDL_Keycode k = ev.key.key;
                    int d = k >= SDLK_0 && k <= SDLK_9 ? (int)(k - SDLK_0)
                          : k >= SDLK_KP_1 && k <= SDLK_KP_9 ? (int)(k - SDLK_KP_1) + 1
                          : k == SDLK_KP_0 ? 0 : -1;
                    size_t l = strlen(ui.lv_buf);
                    if (d >= 0) {
                        if (ui.lv_fresh) { l = 0; ui.lv_fresh = 0; }
                        if (l < 2) { ui.lv_buf[l] = (char)('0' + d); ui.lv_buf[l + 1] = 0; }
                    } else if (k == SDLK_BACKSPACE) {
                        ui.lv_fresh = 0;
                        if (l) ui.lv_buf[l - 1] = 0;
                    } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_TAB) lv_commit(1);
                    else if (k == SDLK_ESCAPE) lv_commit(0);
                    break;
                }
                if (ev.key.key == SDLK_ESCAPE) ui.result = -1;
                else if ((ev.key.key == SDLK_RETURN || ev.key.key == SDLK_KP_ENTER) && ui.st.ready) ui.result = 1;
                else if (ev.key.key == SDLK_TAB) ui.page = (ui.page + 1) % 4;
                break;
            }
        }
        if (ui.result) break;
        uint64_t d0 = SDL_GetTicksNS();
        draw();
        fps_draw += SDL_GetTicksNS() - d0;
        if (shot && shot[0]) {
            static const char *const names[4] = {"play", "options", "changes", "help"};
            if (sc) {   /* the first draw found the page height; scroll and draw again */
                ui.oscroll = ui.scroll = (float)atof(sc);
                draw();
            }
            save_shot(shot, names[ui.page]);
            if (ui.page == 3) ui.result = -1; else ui.page++;
            continue;
        }
        if (autostart && ui.st.ready) {   /* GWPORT_LAUNCHER_AUTO=continue presses Continue */
            if (!strcmp(getenv("GWPORT_LAUNCHER_AUTO"), "continue")) s->load_slot = ui.st.save_slot;
            ui.result = 1;
        }
        if (ui.result == 2) {   /* the dialog is modal, outside the frame */
            ui.result = 0;
            browse(win);
            continue;
        }
        if (ui.result == 3) {
            ui.result = 0;
            pick_patch(win);
            continue;
        }
        uint64_t u0 = SDL_GetTicksNS();
        SDL_UpdateTexture(tex, NULL, cv.px, cv.w * 4);
        SDL_RenderTexture(ren, tex, NULL, NULL);
        fps_up += SDL_GetTicksNS() - u0;
        SDL_RenderPresent(ren);
        if (fps_log && ++fps_n && SDL_GetTicksNS() - fps_t0 >= 2000000000ull) {
            double s = (SDL_GetTicksNS() - fps_t0) / 1e9;
            fprintf(fps_log, "%.1f fps, draw %.1f ms, upload %.1f ms a frame\n", fps_n / s,
                    fps_draw / 1e6 / fps_n, fps_up / 1e6 / fps_n);
            fflush(fps_log);
            fps_t0 = SDL_GetTicksNS();
            fps_draw = fps_up = 0;
            fps_n = 0;
        }
    }
    if (fps_log) fclose(fps_log);

    HFONT fonts[] = {cv.f_sub, cv.f_head, cv.f_body, cv.f_small, cv.f_label, cv.f_button, cv.f_start,
                     cv.f_key};
    SelectObject(cv.dc, cv.old);
    for (size_t i = 0; i < sizeof fonts / sizeof *fonts; i++) DeleteObject(fonts[i]);
    DeleteObject(cv.bmp);
    DeleteDC(cv.dc);
    free(cv.bg);
    memset(&cv, 0, sizeof cv);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return ui.result == 5 ? 5 : ui.result == 1;
}

int launcher_run(GwSettings *s)
{
    int r = run_window(s, 0, 0, 0);
    while (r == 5) r = run_window(s, 1, ui.oscroll, ui.oscroll_max);   /* Launcher size: the window again, on Options */
    return r;
}
