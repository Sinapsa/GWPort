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
static void count_frame(void)
{
    static int enabled = -1, presents;
    static DWORD start;
    static unsigned long frames0;
    if (enabled < 0) enabled = getenv("GWPORT_FPS") != NULL;
    if (!enabled) return;
    DWORD now = GetTickCount();
    if (!start) { start = now; frames0 = lbFrameCount; }
    presents++;
    if (now - start >= 5000) {
        double secs = (now - start) / 1000.0;
        gw_log("fps: %.1f frames, %.1f presents (blits %lu %lu %lu %lu %lu) (er DrawSingleColumn %lu, DrawRefreshColumns %lu, Draw %lu, FragCopy %lu, RefreshFromBScreen %lu, ScrollHandler %lu, edges %lu, RegisterPoint %lu)",
               (lbFrameCount - frames0) / secs, presents / secs, blit_calls[0], blit_calls[1], blit_calls[2], blit_calls[3], blit_calls[4],
               er_calls[ER_DRAW_SINGLE_COLUMN], er_calls[ER_DRAW_REFRESH_COLUMNS], er_calls[ER_MAP_DRAW],
               er_calls[ER_FRAG_COPY], er_calls[ER_REFRESH_FROM_BSCREEN],
               er_calls[ER_SCROLL_HANDLER], er_calls[ER_DRAW_EDGE], er_calls[ER_REGISTER_POINT]);
        memset(blit_calls, 0, sizeof(blit_calls));
        memset(er_calls, 0, sizeof(er_calls));
        presents = 0;
        start = now;
        frames0 = lbFrameCount;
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

/* GWPORT_DUMP=ms: once, ms after start, write b_screen, WScreen and the
 * palette as raw files (dump_bscreen.raw, dump_wscreen.raw, dump_pal.raw;
 * GraphicsScreenWidth x Height bytes each) for offline inspection. */
static void debug_dump(void)
{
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
        trap_watch_stop();
        to = 0;
        return;
    }
    static int logged;
    if (!logged++) gw_log("watch: arming b_screen %08lx, %u bytes", (unsigned long)D32(0x14ca0), n);
    trap_watch_arm((void *)(uintptr_t)D32(0x14ca0), n);
}

/* lbScreenBeforePresent: write the mapped bank back before the screen is
 * shown, and count presents for GWPORT_FPS. */
static void before_present(void)
{
    count_frame();
    debug_dump();
    debug_watch();
    window_end();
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

static uint32_t blit_wrapper(int i, uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    blit_calls[i]++;
    uint32_t r = 0;
    if (wide_screen && (i == 0 || i == 2)) {
        /* The full copy (0xc4a0) and the dirty-block copy (0xcfa0) assume
         * 640x480 and VESA banks; copy the whole work screen instead. */
        uint32_t n = D32(LBD_GFX_W) * D32(LBD_GFX_H);
        memcpy((void *)(uintptr_t)D32(LBD_PHYS_SCREEN), (void *)(uintptr_t)D32(LBD_WSCREEN), n);
    } else {
        window_begin();
        r = wc_call(orig_blit[i], a, d, b, c);
    }
    /* 0xd290 draws the cursor over the frame 0xc4a0 just copied (menu loop
     * at 0x739ce), so it is not a frame of its own: pacing it too halved
     * the menu to 15 fps. */
    if (i != 3) LbScreenLimitFrameRate();
    LbScreenPresent();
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
    extern char wcs_LbScreenSetupAnyMode[], wct_LbScreenFindVideoModes[], wct_LbScreenSwap[];
    extern char wct_LbScreenWaitVbi[], wcs_LbPaletteSet[];
    static const uint8_t setup[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x38};
    static const uint8_t findm[] = {0x51, 0x52, 0xe8, 0x39, 0x3b, 0x00};
    static const uint8_t swap[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x04};
    static const uint8_t vbi[] = {0x52, 0xba, 0xda, 0x03, 0x00, 0x00};
    static const uint8_t pal[] = {0x53, 0x51, 0x52, 0x56, 0x8b, 0x5c, 0x24, 0x14};
    hook_jump(0x8fd40, wcs_LbScreenSetupAnyMode, setup, sizeof(setup));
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
    if (wide && sscanf(wide, "%dx%d", &ww, &wh) == 2) {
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
    }

    /* map sprite buckets and clip resets sized to the screen */
    void map_sprites_install(int width, int height);
    map_sprites_install(wide_screen ? ww : 640, wide_screen ? wh : 480);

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
