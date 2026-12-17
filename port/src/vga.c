/* VGA hardware emulation and the screen hooks.
 *
 * The screen and palette functions themselves are EngineRewrite's SDL3
 * implementations (bflibrary/src/x86-win-sdl); this file hooks them into the
 * game and emulates what the original code expects from VGA hardware:
 *   - the DAC ports 0x3C7-0x3C9 (palette reads/writes by port I/O);
 *   - the 64 KB VGA window at 0xA0000 that some game, library and Smacker
 *     code writes to directly, banked with LbVesaSetPage.
 * The game's own blitters to that window are wrapped so their output is
 * shown. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "er.h"
#include "game.h"
#include "hook.h"
#include "trap.h"

#define MAX_W 1600   /* = LB_SDL_MAX_WIDTH/HEIGHT in sdl_internal.h */
#define MAX_H 1200

/* ------------------------------------------------------------- DAC ports */

static int dac_write, dac_read;
static unsigned char dac_latch[3];

int video_port_in(uint16_t port, uint32_t *value)
{
    switch (port) {
    case 0x3C7: *value = 3; return 1;           /* DAC state: read mode */
    case 0x3C8: *value = dac_write / 3; return 1;
    case 0x3C9: {
        unsigned char pal[768];
        LbPaletteGet(pal);
        *value = pal[dac_read];
        dac_read = (dac_read + 1) % 768;
        return 1;
    }
    case 0x3C6: *value = 0xFF; return 1;
    }
    return 0;
}

int video_port_out(uint16_t port, uint32_t value)
{
    switch (port) {
    case 0x3C7: dac_read = (value & 0xFF) * 3; return 1;
    case 0x3C8: dac_write = (value & 0xFF) * 3; return 1;
    case 0x3C9:
        dac_latch[dac_write % 3] = value & 63;
        if (dac_write % 3 == 2)
            LbPaletteSetEntry(dac_write / 3, dac_latch[0], dac_latch[1], dac_latch[2]);
        dac_write = (dac_write + 1) % 768;
        return 1;
    case 0x3C6: return 1;
    }
    return 0;
}

/* ------------------------------------------------------- the VGA window
 *
 * The window constants in the code are patched to point at vga_window; while
 * the window is in use it holds a copy of the current bank of the physical
 * screen, written back on bank switches and before presenting. */
#define WINDOW_SIZE 0x10000
static uint8_t *vga_window;
static int window_page, window_active;

static uint8_t *bank_ptr(int page, uint32_t *len)
{
    uint8_t *physical = (uint8_t *)(uintptr_t)D32(LBD_PHYS_SCREEN);
    uint32_t off = (uint32_t)page * WINDOW_SIZE, total = MAX_W * MAX_H;
    *len = physical && off < total ? (total - off < WINDOW_SIZE ? total - off : WINDOW_SIZE) : 0;
    return physical + off;
}

static void window_begin(void)
{
    if (window_active) return;
    uint32_t len;
    uint8_t *b = bank_ptr(window_page, &len);
    if (len) memcpy(vga_window, b, len);
    window_active = 1;
}

static unsigned long blit_calls[5];

/* GWPORT_FPS=1 logs game frames (lbFrameCount) and presents per second
 * every 5 seconds. Called before every present (lbScreenBeforePresent). */
extern unsigned long lbScreenStatTweened, lbScreenStatUntweened, lbScreenStatWork[4], lbScreenStatRepeats;
extern double lbScreenStatWorkMax;
double fx_cost(void);
static void count_frame(void)
{
    static int enabled = -1, presents;
    static DWORD start;
    static unsigned long frames0, turns0;
    unsigned long turn = *(unsigned long *)(g_data_base + 0x17472);   /* game turn counter */
    if (enabled < 0) enabled = getenv("GWPORT_FPS") != NULL;
    if (!enabled) return;
    DWORD now = GetTickCount();
    if (!start) { start = now; frames0 = lbFrameCount; turns0 = turn; }
    presents++;
    static uint64_t last_pc;
    static double gap_max;   /* the longest time between two presents */
    static int slow_n;       /* presents more than 20 ms after the last */
    LARGE_INTEGER pcl, pf;
    QueryPerformanceCounter(&pcl);
    QueryPerformanceFrequency(&pf);
    uint64_t pc = (uint64_t)pcl.QuadPart;
    if (last_pc) {
        double g = (double)(pc - last_pc) * 1000.0 / (double)pf.QuadPart;
        if (g > gap_max) gap_max = g;
        if (g > 20.0) slow_n++;
    }
    last_pc = pc;
    if (now - start >= 5000) {
        double secs = (now - start) / 1000.0;
        double fx_max_take(void);
        int fx_slow_take(int *all);
        int fx_all, fx_slow = fx_slow_take(&fx_all);
        gw_log("fps: worst gap %.1f ms, %d over 20 ms, worst fx %.1f ms, fx passes %d (%d over 8 ms)", gap_max, slow_n, fx_max_take(), fx_all, fx_slow);
        gw_log("fps: pictures that stayed two refreshes %lu", lbScreenStatRepeats);
        lbScreenStatRepeats = 0;
        gw_log("fps: frames with an in-between picture %lu, without %lu; frame work <8 ms %lu, 8-12 %lu, 12-16 %lu, over 16 %lu, worst %.1f ms",
               lbScreenStatTweened, lbScreenStatUntweened, lbScreenStatWork[0], lbScreenStatWork[1], lbScreenStatWork[2],
               lbScreenStatWork[3], lbScreenStatWorkMax);
        lbScreenStatTweened = lbScreenStatUntweened = 0;
        memset(lbScreenStatWork, 0, sizeof lbScreenStatWork);
        lbScreenStatWorkMax = 0;
        gap_max = 0;
        slow_n = 0;
        gw_log("fps: %.1f frames, %.1f presents, %.1f turns (target %u tps, turn %lu) fx %.1f ms (blits %lu %lu %lu %lu %lu) (er DrawSingleColumn %lu, DrawRefreshColumns %lu, Draw %lu, FragCopy %lu, RefreshFromBScreen %lu, ScrollHandler %lu, edges %lu, RegisterPoint %lu, radar dots %lu)",
               (lbFrameCount - frames0) / secs, presents / secs, (turn - turns0) / secs,
               *(unsigned char *)(g_data_base + 0x174a3), turn, fx_cost(), blit_calls[0], blit_calls[1], blit_calls[2], blit_calls[3], blit_calls[4],
               er_calls[ER_DRAW_SINGLE_COLUMN], er_calls[ER_DRAW_REFRESH_COLUMNS], er_calls[ER_MAP_DRAW],
               er_calls[ER_FRAG_COPY], er_calls[ER_REFRESH_FROM_BSCREEN],
               er_calls[ER_SCROLL_HANDLER], er_calls[ER_DRAW_EDGE], er_calls[ER_REGISTER_POINT], er_calls[ER_RADAR_DOT]);
        memset(blit_calls, 0, sizeof(blit_calls));
        memset(er_calls, 0, sizeof(er_calls));
        presents = 0;
        start = now;
        frames0 = lbFrameCount;
        turns0 = turn;
    }
}

static void window_end(void)
{
    if (!window_active) return;
    uint32_t len;
    uint8_t *b = bank_ptr(window_page, &len);
    if (len) memcpy(b, vga_window, len);
    window_active = 0;
}

/* LbVesaSetPage(page): page in 64 KB units */
uint32_t vid_vesa_set_page(uint32_t page)
{
    window_end();
    window_page = (int)(int16_t)page;
    D16(0x9f488) = (uint16_t)page;
    window_begin();
    return 1;
}

/* code offsets of 32-bit operands holding 0xA0000-based window addresses */
static const uint32_t window_refs[] = {
    /* game: 640x480 banked copy (0xc4a0) and clear (0xc560) */
    0xc4b8, 0xc4df, 0xc501, 0xc523, 0xc545, 0xc57e, 0xc599, 0xc5b4, 0xc5cf, 0xc5ea,
    /* game: dirty-rectangle copy (0xcfa0), 320x200 copy (0xd3e0) */
    0xd042, 0xd04f, 0xd12e, 0xd1c5, 0xd1fb, 0xd3e5,
    /* library: LbScreenSwapBox / Clear variants, DrawHVLineDirect */
    0x901a3, 0x901fa, 0x9042e, 0x9046e,
    /* Smacker blitters */
    0x9e394, 0x9e691, 0x9e8fa, 0xb5384, 0xb55c6, 0xb565e, 0xb5747,
};

static void window_patch(void)
{
    vga_window = VirtualAlloc(NULL, 2 * WINDOW_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    for (unsigned i = 0; i < sizeof(window_refs) / sizeof(window_refs[0]); i++) {
        uint32_t *op = (uint32_t *)CODE(window_refs[i]);
        if (*op - 0xA0000 >= WINDOW_SIZE)
            gw_fatal("VGA window reference at %06x: unexpected value %08x", window_refs[i], *op);
        *op = (uint32_t)(uintptr_t)vga_window + (*op - 0xA0000);
    }
}

/* GWPORT_HWBP_REPORT=ms: log the hardware-breakpoint writers again (with
 * their hit counts) ms after start; see GWPORT_HWBP below. */
static void hwbp_report_at(void)
{
    static int at = -1;
    static DWORD start;
    if (at < 0) { const char *e = getenv("GWPORT_HWBP_REPORT"); at = e ? atoi(e) : 0; start = GetTickCount(); }
    if (at && GetTickCount() - start >= (DWORD)at) { at = 0; trap_hwbp_report(); }
}

/* GWPORT_DUMP=ms: once, ms after start, write b_screen, WScreen and the
 * palette as raw files (dump_bscreen.raw, dump_wscreen.raw, dump_pal.raw;
 * GraphicsScreenWidth x Height bytes each) for offline inspection. */
static void debug_dump(void)
{
    hwbp_report_at();
    static int at = -1;
    if (at < 0) {
        const char *e = getenv("GWPORT_DUMP");
        at = e ? atoi(e) : 0;
    }
    static DWORD start;
    if (!start) start = GetTickCount();
    if (!at || GetTickCount() - start < (DWORD)at) return;
    at = 0;
    uint32_t n = D32(LBD_GFX_W) * D32(LBD_GFX_H);
    struct { const char *name; const void *p; uint32_t len; } f[3] = {
        { "dump_bscreen.raw", (void *)(uintptr_t)D32(0x14ca0), n },
        { "dump_wscreen.raw", (void *)(uintptr_t)D32(LBD_WSCREEN), n },
    };
    unsigned char pal[768];
    LbPaletteGet(pal);
    f[2].name = "dump_pal.raw"; f[2].p = pal; f[2].len = sizeof(pal);
    for (int i = 0; i < 3; i++) {
        FILE *fp = f[i].p ? fopen(f[i].name, "wb") : NULL;
        if (fp) { fwrite(f[i].p, 1, f[i].len, fp); fclose(fp); }
    }
    gw_log("dumped screens %ux%u", D32(LBD_GFX_W), D32(LBD_GFX_H));
    gw_log("scroll guard: [0x157e8]=%08x &0x85e9a=%08x [0x85e1d]=%02x", D32(0x157e8),
           (unsigned)(g_data_base + 0x85e9a), D8(0x85e1d));
    gw_log("vec: screen %08x map %08x screen_width %d window %dx%d poly_screen %08x", D32(0x104), D32(0x108),
           (int)D32(0x110), (int)D32(0x114), (int)D32(0x118), D32(0x100));
}

static int watch_after_map_on;
/* GWPORT_WATCH_AFTER_MAP=1 (with GWPORT_WATCH=from,to and GWPORT_WATCH_WS=y0,y1):
 * arm the row watch right after the map Draw, so the writers that come after
 * it in the frame are recorded (the map copy writes every row first). */
void vid_watch_after_map(void);
void vid_watch_after_map(void)
{
    int y0, y1;
    const char *ws = getenv("GWPORT_WATCH_WS");
    if (!watch_after_map_on || !ws || sscanf(ws, "%d,%d", &y0, &y1) != 2) return;
    uint32_t pitch = D32(LBD_GFX_W);
    uint32_t buf = getenv("GWPORT_WATCH_BS") ? D32(0x14ca0) : D32(LBD_WSCREEN);
    trap_watch_arm((void *)(uintptr_t)(buf + (uint32_t)y0 * pitch), (uint32_t)(y1 - y0) * pitch);
}

/* GWPORT_WATCH=from,to (ms): between those times, sample which code writes
 * b_screen (re-armed at every present), then log the writers. */
static void debug_watch(void)
{
    static int from = -1, to;
    static DWORD start;
    if (from < 0) {
        const char *e = getenv("GWPORT_WATCH");
        if (!e || sscanf(e, "%d,%d", &from, &to) != 2) from = to = 0;
        start = GetTickCount();
    }
    if (!to) return;
    DWORD t = GetTickCount() - start;
    if (t < (DWORD)from) return;
    uint32_t n = D32(LBD_GFX_W) * D32(LBD_GFX_H);
    if (t >= (DWORD)to) {
        watch_after_map_on = 0;
        trap_watch_stop();
        to = 0;
        return;
    }
    static int logged;
    /* GWPORT_WATCH_WS=y0,y1: watch WScreen rows y0..y1 instead of b_screen */
    int y0, y1;
    const char *ws = getenv("GWPORT_WATCH_WS");
    if (getenv("GWPORT_WATCH_AFTER_MAP")) {   /* armed by vid_watch_after_map */
        watch_after_map_on = 1;
        return;
    }
    if (ws && sscanf(ws, "%d,%d", &y0, &y1) == 2) {
        /* GWPORT_WATCH_BS=1: those rows of b_screen instead of WScreen */
        uint32_t pitch = D32(LBD_GFX_W);
        uint32_t buf = getenv("GWPORT_WATCH_BS") ? D32(0x14ca0) : D32(LBD_WSCREEN);
        if (!logged++) gw_log("watch: arming rows %d..%d of %08lx", y0, y1, (unsigned long)buf);
        trap_watch_arm((void *)(uintptr_t)(buf + (uint32_t)y0 * pitch), (uint32_t)(y1 - y0) * pitch);
        return;
    }
    if (!logged++) gw_log("watch: arming b_screen %08lx, %u bytes", (unsigned long)D32(0x14ca0), n);
    trap_watch_arm((void *)(uintptr_t)D32(0x14ca0), n);
}

/* lbScreenBeforePresent: write the mapped bank back before the screen is
 * shown, and count presents for GWPORT_FPS. */
void zoom_before_present(void);   /* zoom.c */
static void before_present(void)
{
    count_frame();
    debug_dump();
    debug_watch();
    window_end();
    zoom_before_present();
    extern void hotkeys_overlay(void);
    hotkeys_overlay();
}

/* The game's own blitters to the VGA window: run with the window mapped,
 * then show the result. */
static void *orig_blit[5];

extern uint8_t gw_image[];
static int wide_screen;   /* GWPORT_WIDE experiment active */

/* Replace a 32-bit immediate in the game's code, checking the old value. */
static __attribute__((unused)) void patch_imm32(uint32_t off, uint32_t expect, uint32_t value)
{
    uint32_t *imm = (uint32_t *)CODE(off);
    if (*imm != expect)
        gw_fatal("patch at %06x: expected %08x, found %08x", off, expect, *imm);
    *imm = value;
}

/* setup_vecs (EngineRewrite poly_setup.c) for the game: in widescreen the
 * game's 640/480 sizes become the screen's. */
void setup_vecs(unsigned char *screen, unsigned char *map, long screen_width,
    long window_width, long window_height);
void vid_setup_vecs(uint32_t screen, uint32_t map, long screen_width, long window_width,
    long window_height, uint32_t ret);
void vid_setup_vecs(uint32_t screen, uint32_t map, long screen_width, long window_width,
    long window_height, uint32_t ret)
{
    if (getenv("GWPORT_LOGVECS")) {
        static uint32_t seen[64][4];
        static int nseen;
        uint32_t key[4] = { ret, (uint32_t)screen_width, (uint32_t)window_width, (uint32_t)window_height };
        int k;
        for (k = 0; k < nseen && memcmp(seen[k], key, sizeof(key)); k++) {}
        if (k == nseen && nseen < 64 && (memcpy(seen[nseen++], key, sizeof(key)), 1))
            gw_log("setup_vecs(%08lx, %08lx, %ld, %ld, %ld) from %06lx", (unsigned long)screen,
                   (unsigned long)map, screen_width, window_width, window_height,
                   (unsigned long)(ret - (uint32_t)(uintptr_t)gw_image));
    }
    setup_vecs((unsigned char *)(uintptr_t)screen, (unsigned char *)(uintptr_t)map, screen_width,
               window_width, window_height);
}

/* Widescreen: the buffers are allocated at wide_w x wide_h (mode 13), but
 * the screen only uses that size while the level interface (ifcPls) is
 * plugged in. The front end, options and briefing keep a centred 640x480,
 * drawn with a 640 stride into the larger buffers. */
#define IFC_PLUG_IN   0x157ec   /* IFCBase::plugIn: interface to switch to */
#define IFC_PULL_OUT  0x157f0
#define IFC_PLS       0x85e9a   /* the level (planetside) interface */
#define LBD_MOUSE_WIN 0x9ca90   /* MouseWindowX, Y, Width, Height */
#define LBD_MOUSE_X   0x9caa0   /* MouseX, MouseY */
int vid_map_redraw_pending;
static int wide_w = 640, wide_h = 480;   /* the largest level canvas (buffers) */
/* zoom.c */
int zoom_config(int *max_w, int *max_h);
void zoom_level_canvas(int *w, int *h);
void zoom_reset(void);
#define IFC_OPTIONS      0x86034     /* the options screen's interface pointer */
static int zoom_reset_pending;   /* a save was loaded: the level starts at 1x */
void zoom_level_set(int active, int w, int h);
int zoom_cursor_layer(void);
void zoom_before_present(void);
void zoom_install(void);
void goophelp_install(void);
void specinfo_install(void);
/* mapsprites.c: screen size for the inlined on-screen tests and the strip */
extern int32_t map_os_w, map_os_h;
#define LB_KEY_ON_ESC 0x9caf1   /* lbKeyOn[1] */
static int options_esc_armed;      /* see vid_options_hit */
static int screen_w = 640, screen_h = 480;

/* WScreen re-laid from pitch w0 to w1, keeping the top-left min(w0, w1) x
 * min(h0, h1) (the side panel, which is not redrawn every frame) */
static void relayout(uint8_t *buf, int w0, int h0, int w1, int h1)
{
    int rows = h0 < h1 ? h0 : h1, cols = w0 < w1 ? w0 : w1;
    if (w1 > w0) {
        for (int y = rows - 1; y >= 0; y--) {
            memmove(buf + (size_t)y * w1, buf + (size_t)y * w0, (size_t)cols);
            memset(buf + (size_t)y * w1 + cols, 0, (size_t)(w1 - cols));
        }
    } else {
        for (int y = 0; y < rows; y++)
            memmove(buf + (size_t)y * w1, buf + (size_t)y * w0, (size_t)cols);
    }
    if (h1 > rows)
        memset(buf + (size_t)rows * w1, 0, (size_t)(h1 - rows) * w1);
}

/* After a mid-level canvas switch the physical screen is cleared; until a
 * frame is copied into it (blit 0 / 2), a present of it alone (blit 3, the
 * cursor-only update the level does on some frames, e.g. while scrolling)
 * would show a black frame. Such presents are skipped meanwhile: the window
 * keeps the last frame. */
static int phys_stale;
static int keep_layout;   /* set_screen_size: relayout WScreen instead of clearing it */

static void set_screen_size(int w, int h)
{
    if (w == screen_w && h == screen_h && (int)D32(LBD_GFX_W) == w && (int)D32(LBD_GFX_H) == h)
        return;
    gw_log("screen size %dx%d -> %dx%d", screen_w, screen_h, w, h);
    int w0 = screen_w, h0 = screen_h;
    screen_w = w;
    screen_h = h;
    D32(LBD_PHYS_W) = (uint32_t)w;
    D32(LBD_PHYS_H) = (uint32_t)h;
    D32(LBD_GFX_W) = (uint32_t)w;
    D32(LBD_GFX_H) = (uint32_t)h;
    GAME_CALL(0x86338, 0, 0, (uint32_t)w, (uint32_t)h);   /* graphics window */
    /* raster vectors (poly_screen, vec_screen_width...): the map is drawn
     * before the game sets them for the frame (as GWRecomp restores
     * 0x100..0x118 on its switch) */
    setup_vecs((unsigned char *)(uintptr_t)D32(LBD_WSCREEN), 0, w, w, h);
    D32(LBD_MOUSE_WIN) = 0;
    D32(LBD_MOUSE_WIN + 4) = 0;
    D32(LBD_MOUSE_WIN + 8) = (uint32_t)w;
    D32(LBD_MOUSE_WIN + 12) = (uint32_t)h;
    static const uint32_t pos[] = { LBD_MOUSE_X, LBD_MMOUSE_X };
    for (unsigned i = 0; i < 2; i++) {
        if ((int)D32(pos[i]) >= w) D32(pos[i]) = (uint32_t)(w - 1);
        if ((int)D32(pos[i] + 4) >= h) D32(pos[i] + 4) = (uint32_t)(h - 1);
    }
    /* stale pixels laid out for the old width */
    if (keep_layout && w0 > 0 && h0 > 0) {
        /* b_screen holds the panel too: the refresh after ForceRedraw
         * copies it back from there */
        relayout((uint8_t *)(uintptr_t)D32(LBD_WSCREEN), w0, h0, w, h);
        if (D32(0x14ca0))
            relayout((uint8_t *)(uintptr_t)D32(0x14ca0), w0, h0, w, h);
    } else
        memset((void *)(uintptr_t)D32(LBD_WSCREEN), 0, (size_t)wide_w * wide_h);
    if (D32(LBD_PHYS_SCREEN))
        memset((void *)(uintptr_t)D32(LBD_PHYS_SCREEN), 0, (size_t)wide_w * wide_h);
    /* b_screen is laid out for the old width (and the save code uses it as
     * scratch): MapDisplay::ForceRedraw at the next map Draw */
    vid_map_redraw_pending = 1;
}

/* zoom.c: the level canvas changes size mid-level (map zoom) */
void vid_set_level_canvas(int w, int h);
void vid_set_level_canvas(int w, int h)
{
    keep_layout = 1;
    phys_stale = 1;
    set_screen_size(w, h);
    keep_layout = 0;
    map_os_w = w;
    map_os_h = h;
    void map_sprites_resize(int width, int height);
    map_sprites_resize(w, h);
}

static int ifc_wants_wide(uint32_t ifc)
{
    return wide_screen && ifc == g_data_base + IFC_PLS;
}

/* Main loop, between pullOut->PullOut() and plugIn->PlugIn() (0x82824):
 * size the screen for the incoming interface. Returns plugIn, which the
 * replaced instruction loaded into EAX. */
uint32_t vid_interface_switch(void);
uint32_t vid_interface_switch(void)
{
    uint32_t in = D32(IFC_PLUG_IN);
    options_esc_armed = 0;
    { void techlevel_switch(uint32_t in); techlevel_switch(in); }
    {   /* GWPORT_HWBP=x,y[;x,y...]: hardware write breakpoints on up to four
         * WScreen pixels (at the wide pitch), armed at every interface
         * switch; each new writer is logged with its call chain (trap.c) */
        const char *e = getenv("GWPORT_HWBP");
        uint32_t a[4];
        int n = 0, hx, hy, used;
        while (e && n < 4 && sscanf(e, "%d,%d%n", &hx, &hy, &used) == 2) {
            a[n++] = D32(LBD_WSCREEN) + (uint32_t)(hy * wide_w + hx);
            e += used;
            if (*e == ';') e++;
        }
        /* GWPORT_HWBP_DATA=off[;off...]: data-object bytes, read or written */
        uint32_t rw = 0;
        const char *dv = getenv("GWPORT_HWBP_DATA");
        unsigned long doff;
        while (dv && n < 4 && sscanf(dv, "%lx%n", &doff, &used) == 1) {
            rw |= 1u << n;
            a[n++] = g_data_base + (uint32_t)doff;
            dv += used;
            if (*dv == ';') dv++;
        }
        /* GWPORT_HWBP_MOUSE=1: the gadgets' mouse x (data 0x17668 points to it) */
        if (getenv("GWPORT_HWBP_MOUSE") && D32(0x17668) && n < 4) {
            rw |= 1u << n;
            a[n++] = D32(0x17668);
        }
        if (n) { trap_hwbp_arm(a, n, rw); gw_log("hwbp armed on %d addresses", n); }
    }
    if (wide_screen) {
        gw_log("interface %06lx -> %06lx", (unsigned long)(D32(IFC_PULL_OUT) - g_data_base),
               (unsigned long)(in - g_data_base));
        if (ifc_wants_wide(in)) {
            /* a level entered other than back from the options screen (a
             * new game, the next level), or after a Load there: at 1x */
            if (D32(IFC_PULL_OUT) != g_data_base + IFC_OPTIONS || zoom_reset_pending) zoom_reset();
            zoom_reset_pending = 0;
            int lw = wide_w, lh = wide_h;
            zoom_level_canvas(&lw, &lh);
            set_screen_size(lw, lh);
            map_os_w = lw;
            map_os_h = lh;
            void map_sprites_resize(int width, int height);
            map_sprites_resize(lw, lh);
            zoom_level_set(1, lw, lh);
            void map_start_recentre(void);
            map_start_recentre();
        } else {
            set_screen_size(640, 480);
            zoom_level_set(0, 640, 480);
        }
    }
    return in;
}

/* GWPORT_LOAD=N (1..8): load save slot N at startup without simulated input.
 * Once the main menu is up, the options screen is requested the way the
 * menu's Options button and the main loop do it (0x157f0 = the current
 * interface, 0x157ec = IFCOptions); on the options screen's first update the
 * gadget hit test answers 4, the Load button, with slot N-1 selected
 * (this+4). Load then runs the game's own path (IFCOptions::Update 0x5aca7:
 * save\saveN.sav, Game::Load, level interface). The interface pointers
 * point at the object's vtable member (+0x130); Update's `this` and the
 * slot fields are relative to the object itself. */
#define IFC_CURRENT      0x157e8
#define IFC_MAIN_MENU    0x84ad8
#define IFC_OPTIONS_THIS 0x85f04     /* the IFCOptions object (= pointer - 0x130) */
static int autoload_slot = -1;   /* 0-based; -1 not read yet */
static int autoload_state;       /* 0 off, 1 wait for the menu, 2 options requested, 3 done */

#define IFC_LEVEL_PTR    0x85e9a

/* The debug command `load N` (debugcmd.c): the same path, from the main
 * menu or from a level. */
void vid_autoload_request(int slot);
void vid_autoload_request(int slot)
{
    autoload_slot = slot;
    autoload_state = 1;
}

void vid_autoload_poll(void);
void vid_autoload_poll(void)
{
    if (autoload_slot == -1) {
        const char *e = getenv("GWPORT_LOAD");
        int n = e ? atoi(e) : 0;
        autoload_slot = n - 1;
        autoload_state = n >= 1 && n <= 8;
        if (e && !autoload_state) gw_log("autoload: GWPORT_LOAD=%s is not a slot 1..8", e);
        if (autoload_slot < 0) autoload_slot = -2;
    }
    if (autoload_state != 1 || D32(IFC_PLUG_IN) ||
        (D32(IFC_CURRENT) != g_data_base + IFC_MAIN_MENU && D32(IFC_CURRENT) != g_data_base + IFC_LEVEL_PTR))
        return;
    D32(IFC_PULL_OUT) = D32(IFC_CURRENT);
    D32(IFC_PLUG_IN) = g_data_base + IFC_OPTIONS;
    autoload_state = 2;
    gw_log("autoload: menu or level up, opening options for slot %d", autoload_slot + 1);
}

/* ESC closes the options screen like its OK button (gadget 9, which goes
 * back to the interface that opened it). Wraps the gadget hit test in
 * IFCOptions::Update (call at 0x5ab41). Not while a save name is being
 * typed (this+0x126 >= 0), and only after ESC was up once on this screen,
 * so the ESC that opened options does not close it again. Also answers
 * the autoload's Load (above). */
uint32_t vid_options_hit(uint32_t ifc);
uint32_t vid_options_hit(uint32_t ifc)
{
    uint32_t id = GAME_CALL(0x98ed0, ifc, ifc, 0, 0) & 0xffff;
    /* Load on a used slot: the level comes back at 1x (vid_interface_switch) */
    if (id == 4 && ifc == g_data_base + IFC_OPTIONS_THIS && D8(IFC_OPTIONS_THIS + 0x19 + D8(IFC_OPTIONS_THIS + 4)))
        zoom_reset_pending = 1;
        { void techlevel_loaded(void); techlevel_loaded(); }
    if (autoload_state == 2 && ifc == g_data_base + IFC_OPTIONS_THIS) {
        autoload_state = 3;
        uint32_t o = IFC_OPTIONS_THIS;
        if (!D8(o + 0x19 + (uint32_t)autoload_slot)) {
            gw_log("autoload: save slot %d is empty", autoload_slot + 1);
        } else {
            D8(o + 4) = (uint8_t)autoload_slot;
            zoom_reset_pending = 1;   /* as the Load button: the level comes back at 1x */
            { void techlevel_loaded(void); techlevel_loaded(); }
            gw_log("autoload: loading save slot %d", autoload_slot + 1);
            return 4;   /* the Load button */
        }
    }
    if (!D8(LB_KEY_ON_ESC)) {
        options_esc_armed = 1;
    } else if (options_esc_armed && id > 9 && (int8_t)D8(ifc - g_data_base + 0x126) < 0) {
        D8(LB_KEY_ON_ESC) = 0;
        options_esc_armed = 0;
        id = 9;
    }
    return id;
}

/* The level's gadget hit test (call at 0x1140a in the planetside update).
 * 0x685c0 sets the map gadget (id 5) to x = leftEdge .. screen width
 * (through the pointer at data 0x858f8: x at +0x2c, w at +0x30). In wide
 * mode the map is also shown under the side panel (x < leftEdge, y >= 480),
 * so the map gadget is the whole screen width, except while the pointer is
 * over the panel itself (x < leftEdge, y < 480): then it starts at leftEdge
 * as in the original, so the panel keeps its clicks and no map hover state
 * is set there. Done before every hit test, because the hit test also sets
 * the gadget's hover/press state that the click code uses. */
#define LEVEL_MOUSE_PTR 0x17668     /* -> mouse x, y (SWORD) the gadgets use */
#define MAP_LEFT_EDGE   0x6cd8d     /* mapDisplay.leftEdge */
#define MAP_GADGET_PTR  0x858f8     /* -> the map gadget, minus 0x2c */
uint32_t vid_level_hit(uint32_t a, uint32_t d);
uint32_t vid_level_hit(uint32_t a, uint32_t d)
{
    uint32_t g = D32(MAP_GADGET_PTR), mp = D32(LEVEL_MOUSE_PTR);
    int left = (int16_t)D16(MAP_LEFT_EDGE);
    if (g && mp && left > 0) {
        const int16_t *m = (const int16_t *)(uintptr_t)mp;
        int16_t *gx = (int16_t *)(uintptr_t)(g + 0x2c), *gw = (int16_t *)(uintptr_t)(g + 0x30);
        int over_panel = m[0] < left && m[1] < 480;
        *gx = (int16_t)(over_panel ? left : 0);
        *gw = (int16_t)(over_panel ? screen_w - left : screen_w);
    }
    return GAME_CALL(0x98ed0, a, d, 0, 0);
}

/* LbScreenSetupAnyMode, keeping the size of the current interface. */
int vid_screen_setup(int mode, long width, long height, unsigned char *palette);
int vid_screen_setup(int mode, long width, long height, unsigned char *palette)
{
    int r = LbScreenSetupAnyMode(mode, width, height, palette);
    if (wide_screen && mode == 13) {
        int w = screen_w, h = screen_h;
        screen_w = screen_h = 0;   /* force */
        set_screen_size(w, h);
    }
    return r;
}

static uint32_t blit_wrapper(int i, uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    static int deferred;   /* a frame's picture waiting for the cursor blit */
    static int last, paired;   /* the last blit; the last full copy was followed by the cursor */
    blit_calls[i]++;
    if (i == 3) paired = last == 0;
    else if (last == 0) paired = 0;
    last = i;
    if (deferred && i != 3) {
        deferred = 0;
        if (!phys_stale) LbScreenPresent();
    }
    uint32_t r = 0;
    if (screen_w != 640 && (i == 0 || i == 2)) {
        /* The full copy (0xc4a0) and the dirty-block copy (0xcfa0) assume
         * 640x480 and VESA banks; copy the whole work screen instead. */
        uint32_t n = D32(LBD_GFX_W) * D32(LBD_GFX_H);
        /* a bank still mapped (blit 3, the cursor-only update, maps one) goes
         * back first: written back at the present, it would put an older
         * 64 KB band over this frame (black right after a canvas switch) */
        window_end();
        memcpy((void *)(uintptr_t)D32(LBD_PHYS_SCREEN), (void *)(uintptr_t)D32(LBD_WSCREEN), n);
    } else {
        window_begin();
        r = wc_call(orig_blit[i], a, d, b, c);
    }
    /* 0xd290 draws the cursor over the frame 0xc4a0 just copied (menu loop
     * at 0x739ce), so it is not a frame of its own: pacing it too halved
     * the menu to 15 fps. */
    if (i == 0 || i == 2) phys_stale = 0;
    if (i != 3) LbScreenLimitFrameRate();
    /* with the port's cursor layer the cursor blit drew nothing: its
     * picture would repeat the frame's (and with vsync wait a refresh) */
    /* With vsync every picture waits for a refresh. Where the game draws
     * the cursor (menus), the full copy's picture waits for the cursor
     * blit that follows it, so one picture shows both; anything else
     * first shows it then. */
    int cursor_layer = zoom_cursor_layer();
    if (lbScreenVSync && i == 0 && paired && !cursor_layer && !phys_stale) deferred = 1;
    else if (!phys_stale && !(i == 3 && cursor_layer)) LbScreenPresent();
    if (i == 3) deferred = 0;
    LbWindowsControl();
    return r;
}

uint32_t vid_blit0(uint32_t a, uint32_t d, uint32_t b, uint32_t c) { return blit_wrapper(0, a, d, b, c); }
uint32_t vid_blit1(uint32_t a, uint32_t d, uint32_t b, uint32_t c) { return blit_wrapper(1, a, d, b, c); }
uint32_t vid_blit2(uint32_t a, uint32_t d, uint32_t b, uint32_t c) { return blit_wrapper(2, a, d, b, c); }
uint32_t vid_blit3(uint32_t a, uint32_t d, uint32_t b, uint32_t c) { return blit_wrapper(3, a, d, b, c); }
uint32_t vid_blit4(uint32_t a, uint32_t d, uint32_t b, uint32_t c) { return blit_wrapper(4, a, d, b, c); }

/* ------------------------------------------------------------------ hooks */

void video_hooks_install(void)
{
    /* EngineRewrite x86-win-sdl replacements (thunks in hookthunk.S) */
    extern char wcs_vid_screen_setup[], wct_LbScreenFindVideoModes[], wct_LbScreenSwap[];
    extern char wct_LbScreenWaitVbi[], wcs_LbPaletteSet[];
    static const uint8_t setup[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x38};
    static const uint8_t findm[] = {0x51, 0x52, 0xe8, 0x39, 0x3b, 0x00};
    static const uint8_t swap[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x04};
    static const uint8_t vbi[] = {0x52, 0xba, 0xda, 0x03, 0x00, 0x00};
    static const uint8_t pal[] = {0x53, 0x51, 0x52, 0x56, 0x8b, 0x5c, 0x24, 0x14};
    hook_jump(0x8fd40, wcs_vid_screen_setup, setup, sizeof(setup));
    hook_jump(0x8ff90, wct_LbScreenFindVideoModes, findm, sizeof(findm));
    hook_jump(0x8ffe0, wct_LbScreenSwap, swap, sizeof(swap));
    hook_jump(0x907f8, wct_LbScreenWaitVbi, vbi, sizeof(vbi));
    hook_jump(0x9deac, wcs_LbPaletteSet, pal, sizeof(pal));
    lbScreenBeforePresent = before_present;
    extern char wct_vid_setup_vecs[];
    static const uint8_t setup_vecs_start[] = { 0x55, 0x8b, 0xec, 0x83, 0xc4, 0xf0 };
    hook_jump(0xd8963, wct_vid_setup_vecs, setup_vecs_start, sizeof(setup_vecs_start));
    const char *limit = getenv("GWPORT_FPS_LIMIT");
    if (limit) lbFrameRateLimit = (unsigned)atoi(limit);
    if (getenv("GWPORT_NOGRAB")) lbMouseGrab = 0;
    /* Widescreen experiment: GWPORT_WIDE=WxH makes mode 13 (the game's
     * 640x480) that size. The game sizes W_SCREEN/B_SCREEN from this entry
     * (0xc440). */
    const char *wide = getenv("GWPORT_WIDE");
    int ww = 640, wh = 480;
    int wide_ok = wide && sscanf(wide, "%dx%d", &ww, &wh) == 2 && ww >= 640 && wh >= 480;
    if (wide_ok && (ww > 3840 || wh > 2160)) {   /* LB_SDL_MAX_WIDTH/HEIGHT */
        gw_log("GWPORT_WIDE=%s: over 3840x2160, ignored", wide);
        wide_ok = 0;
    }
    if (!wide_ok) {
        ww = 640;
        wh = 480;
        wide_ok = zoom_config(&ww, &wh);   /* GWPORT_MODE */
    }
    if (wide_ok) {
        wide_w = ww;
        wide_h = wh;
        D16(LB_SCREEN_MODE_INFO + 13 * 38) = (uint16_t)ww;
        D16(LB_SCREEN_MODE_INFO + 13 * 38 + 2) = (uint16_t)wh;
        lbScreenGraphicsFollowsMode = 1;
        wide_screen = 1;
        gw_log("widescreen experiment: mode 13 = %dx%d", ww, wh);
        /* full b_screen -> WScreen copies with a fixed 640x480 length */
        static const uint32_t screen_copies[] = { 0x590f, 0x5a562 };
        for (unsigned i = 0; i < sizeof(screen_copies) / sizeof(screen_copies[0]); i++) {
            uint32_t *imm = (uint32_t *)CODE(screen_copies[i]);
            if (*imm != 640 * 480)
                gw_fatal("screen copy at %06x: unexpected length %08x", screen_copies[i], *imm);
            *imm = (uint32_t)(ww * wh);
        }
        /* b_screen is allocated as GraphicsScreenWidth x Height (0x82b71),
         * which is 640x480 outside the level: allocate it at the wide size. */
        static const uint8_t bscreen_size[] = { 0xa1, 0x78, 0xca, 0x09, 0x00, 0x0f, 0xaf, 0x05 };
        uint8_t *bs = CODE(0x82b71);
        if (bs[0] != bscreen_size[0] || bs[5] != 0x0f || bs[6] != 0xaf || bs[7] != 0x05)
            gw_fatal("b_screen allocation at 082b71: unexpected code");
        uint32_t bsize = (uint32_t)(ww * wh);
        bs[0] = 0xb8;                       /* mov eax, W*H */
        memcpy(bs + 1, &bsize, 4);
        memset(bs + 5, 0x90, 7);            /* was imul eax, [GraphicsScreenHeight] */
    }

    /* interface switches (vid_interface_switch): screen size per interface
     * in wide mode, and the options ESC state */
    extern char wct_vid_interface_switch[], wct_vid_options_hit[];
    uint8_t *p = CODE(0x82824);
    uint32_t operand;
    memcpy(&operand, p + 1, 4);
    if (p[0] != 0xa1 || operand != g_data_base + IFC_PLUG_IN)
        gw_fatal("interface switch at 082824: unexpected code");
    int32_t rel = (int32_t)((uintptr_t)wct_vid_interface_switch - (uintptr_t)(p + 5));
    p[0] = 0xe8;
    memcpy(p + 1, &rel, 4);
    hook_call(0x5ab41, wct_vid_options_hit, 0x98ed0);   /* ESC closes options */

    if (wide_screen) {   /* map clicks in the strip under the side panel */
        extern char wct_vid_level_hit[];
        hook_call(0x1140a, wct_vid_level_hit, 0x98ed0);
    }

    /* map sprite buckets and clip resets sized to the screen */
    void map_sprites_install(int width, int height);
    map_sprites_install(wide_screen ? ww : 640, wide_screen ? wh : 480);
    zoom_install();
    goophelp_install();   /* goop capacity in the goop tooltip (goophelp.c) */
    specinfo_install();   /* specialist speed and race in the panel (specinfo.c) */
    void pool_install(void);
    pool_install();   /* helper threads for the port's picture work (pool.c) */
    void fx_install(void);
    fx_install();   /* water and GOOP (fx.c) */
    void hotkeys_install(void);
    hotkeys_install();   /* F9, F10, + / - (hotkeys.c) */

    /* VGA window emulation */
    extern char wct_vid_vesa_set_page[];
    static const uint8_t setpage[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x89, 0xc7};
    hook_jump(0x93a5c, wct_vid_vesa_set_page, setpage, sizeof(setpage));
    window_patch();
    extern char wct_vid_blit0[], wct_vid_blit1[], wct_vid_blit2[], wct_vid_blit3[], wct_vid_blit4[];
    static const uint8_t c4a0[] = {0x51, 0x56, 0x57, 0x80, 0x3d};
    static const uint8_t c560[] = {0x53, 0x52, 0x80, 0x3d};
    static const uint8_t push6[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x55};
    static const uint8_t d3e0[] = {0x53, 0x51, 0x52, 0x56, 0xbb};
    orig_blit[0] = hook_wrap(0xc4a0, wct_vid_blit0, 10, c4a0, sizeof(c4a0));  /* 640x480 copy */
    orig_blit[1] = hook_wrap(0xc560, wct_vid_blit1, 9, c560, sizeof(c560));   /* 640x480 clear */
    orig_blit[2] = hook_wrap(0xcfa0, wct_vid_blit2, 6, push6, sizeof(push6)); /* dirty rectangles */
    orig_blit[3] = hook_wrap(0xd290, wct_vid_blit3, 6, push6, sizeof(push6));   /* cursor overlay */
    orig_blit[4] = hook_wrap(0xd3e0, wct_vid_blit4, 9, d3e0, sizeof(d3e0));   /* 320x200 copy */
}
