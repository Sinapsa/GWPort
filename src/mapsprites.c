/* Map sprites on screens other than 640x480 (grid sizing step 4).
 *
 * MapDisplay::PutThingInBucket (0x68b30) sorts the things in view into
 * buckets by screen row: MapDisplay::buckets[480] (+0xa3b), with things
 * above the screen in bucket 0 and below it in bucket 479. StaticSetZones
 * (0x69100) and DrawMapSprites (0x69320) walk the buckets from +0xa3b up to
 * +0x11bb (numBucketThings, the field after the array). A taller screen
 * would index past the array, so:
 *
 *  - the buckets move to map_buckets[] here: the mapDisplay object is the
 *    global at data 0x6cd70 (every caller passes it), so its md-relative
 *    displacements +0xa3b / +0x11bb can point at this array instead;
 *  - the "below the screen" bucket 479 becomes height - 1;
 *  - the clip-window resets 0x5ee60(0, 0, 640, 480) at the end of
 *    StaticSetZones and DrawMapSprites use the screen size.
 *
 * At 640x480 this behaves exactly as the original. GWPORT_NO_ER=1 leaves
 * these patches out too (original code for A/B runs). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hook.h"
#include "trap.h"

#define MAP_DISPLAY       0x6cd70   /* data offset of the mapDisplay object */
#define MD_BUCKETS        0xa3b     /* MapBucketThing *buckets[480] */
#define MD_BUCKETS_END    0x11bb    /* numBucketThings, right after the array */
#define MAX_BUCKETS       2160   /* screen rows, up to UHD */

static uint32_t map_buckets[MAX_BUCKETS];   /* MapBucketThing * */

static void patch32(uint32_t off, uint32_t expect, uint32_t value)
{
    uint32_t *p = (uint32_t *)CODE(off);
    if (*p != expect)
        gw_fatal("map sprites: patch at %06x: expected %08x, found %08x - wrong GW.EXE version?",
                 off, expect, *p);
    *p = value;
}

/* Sprites in the strip under the side panel (wide mode, screen taller than
 * 480). The panel covers x < leftEdge, y < 480; below it the map is drawn
 * (ER MapDisplay::DrawUnderPanel), so things there must be drawn too:
 *
 *  - PutThingInBucket culls things left of the view at x < -40 (view
 *    relative); map_cull_left lowers that to -(leftEdge + 40);
 *  - StaticSetZones and DrawMapSprites set the graphics window to
 *    x = leftEdge and pass view-relative x to each thing's Draw; the window
 *    now starts at x = 0 and map_strip_dx (= leftEdge) is added to the x.
 *    DrawMapSprites' sprite clip (0x5ee60, used by text) moves the same way;
 *  - ER MapDisplay::Draw saves the panel (x < leftEdge, y < 480) before the
 *    sprite passes and restores it afterwards, so sprites only show in the
 *    strip. It also sets map_strip_dx / map_cull_left every frame. */
/* Inlined MapDisplay::IsOnScreen(x, y) (out of line at 0x154e0, never
 * called): 0 <= x < 640 - leftEdge && 0 <= y < 480. Map overlays use it
 * to skip things off screen: the selection arrow over people, the range
 * markers of ProjectLine (0x6bf1e) / ProjectCircle (0x6c157), ...
 * Pairs: imm32 of `mov $640, reg`, imm32 of `cmp $480, eax`. */
static const uint32_t on_screen[][2] = {
    {0xe802, 0xe825}, {0xe880, 0xe89b}, {0x12e6d, 0x12e88}, {0x154ef, 0x15507},
    {0x46ee5, 0x46f00}, {0x54739, 0x54754}, {0x5ba3a, 0x5ba55}, {0x5c644, 0x5c65e},
    {0x6bf1e, 0x6bf32}, {0x6c157, 0x6c16b},
};

int32_t map_strip_dx;
int32_t map_os_xmin;               /* -map_strip_dx */
int32_t map_os_w, map_os_h;        /* screen size for the on-screen tests */
uint8_t map_os_xneg;
int32_t map_cull_left = -40;
uint32_t map_cull_target;
uint32_t map_left_edge_ptr;        /* &mapDisplay.leftEdge (data 0x6cd8d) */

extern char map_os_x_ebx[], map_os_x_edx[], map_os_y[];
extern char map_stub_cull[], map_stub_draw_ebp[], map_stub_draw_edi[], map_stub_draw_sel[],
    wct_map_strip_window[];

uint32_t map_strip_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
uint32_t map_strip_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    return GAME_CALL(0x86338, x - (uint32_t)map_strip_dx, y, w + (uint32_t)map_strip_dx, h);
}

/* ...and DrawMapSprites' sprite clip (0x5ee60 at 0x6935c), the same
 * window: the font renderer 0x5f120 draws relative to it, not to the
 * graphics window, so text a thing draws (the other players' name labels
 * over their people in a network game, 0x33fb0 / 0x34064) was moved right
 * by leftEdge a second time. */
uint32_t map_strip_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
uint32_t map_strip_clip(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    return GAME_CALL(0x5ee60, x - (uint32_t)map_strip_dx, y, w + (uint32_t)map_strip_dx, h);
}

/* The same for windows a thing's Draw sets itself, but only during a strip
 * pass (the current window starts at x = 0); elsewhere unchanged. */
uint32_t map_strip_window_thing(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
uint32_t map_strip_window_thing(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    if (map_strip_dx > 0 && D32(0x9ca80) == 0 && (int32_t)x == map_strip_dx)
        return map_strip_window(x, y, w, h);
    return GAME_CALL(0x86338, x, y, w, h);
}

/* The leaf sprite drawers, relative to the graphics window: 0x88fb0
 * (eax = x, edx = y, ebx = sprite), 0x89a20 (the same plus ecx, a colour
 * table) and 0x804e0 (one colour in cl, e.g. the walk-target flag through
 * 0x819c0). LbSpriteDraw-style entry points such as 0x863e0 / 0x865f0 end
 * in one of them. Overlays drawn after the map (walk
 * flag, selection arrow, building ghost, range markers) use a graphics
 * window of exactly the map view, (leftEdge, 0, W - leftEdge, H), so they
 * were cut off at x = leftEdge. While the strip is on, a sprite drawn in that
 * window is drawn a second time through a window of only the strip,
 * (0, 480, leftEdge, H - 480), at the same screen position. Each part is
 * clipped by the game's own code, and the panel above is never touched. */
#define LBD_GWIN_X 0x9ca80          /* lbDisplay.GraphicsWindowX, Y, Width, Height */
static void *orig_sprite_draw[3];

static uint32_t sprite_draw(int i, uint32_t x, uint32_t y, uint32_t spr, uint32_t c)
{
    void *orig = orig_sprite_draw[i];
    uint32_t r = wc_call(orig, x, y, spr, c);
    int32_t le = map_strip_dx;
    if (le > 0) {
        int32_t wx = (int32_t)D32(LBD_GWIN_X), wy = (int32_t)D32(LBD_GWIN_X + 4);
        int32_t ww = (int32_t)D32(LBD_GWIN_X + 8), wh = (int32_t)D32(LBD_GWIN_X + 12);
        if (wx == le && wy == 0 && ww == map_os_w - le && wh == map_os_h && wh > 480) {
            GAME_CALL(0x86338, 0, 480, (uint32_t)le, (uint32_t)(wh - 480));
            wc_call(orig, (uint32_t)((int32_t)x + le), (uint32_t)((int32_t)y - 480), spr, c);
            GAME_CALL(0x86338, (uint32_t)wx, (uint32_t)wy, (uint32_t)ww, (uint32_t)wh);
        }
    }
    return r;
}

uint32_t map_sprite_draw0(uint32_t x, uint32_t y, uint32_t spr, uint32_t c);
uint32_t map_sprite_draw0(uint32_t x, uint32_t y, uint32_t spr, uint32_t c)
{
    return sprite_draw(0, x, y, spr, c);
}

uint32_t map_sprite_draw1(uint32_t x, uint32_t y, uint32_t spr, uint32_t c);
uint32_t map_sprite_draw1(uint32_t x, uint32_t y, uint32_t spr, uint32_t c)
{
    return sprite_draw(1, x, y, spr, c);
}

uint32_t map_sprite_draw2(uint32_t x, uint32_t y, uint32_t spr, uint32_t c);
uint32_t map_sprite_draw2(uint32_t x, uint32_t y, uint32_t spr, uint32_t c)
{
    return sprite_draw(2, x, y, spr, c);
}

/* replace len bytes at off (which must match expect) with a call + NOPs */
static void patch_call(uint32_t off, const void *target, const uint8_t *expect, int len)
{
    uint8_t *p = CODE(off);
    for (int i = 0; i < len; i++)
        if (p[i] != expect[i])
            gw_fatal("map sprites: code at %06x differs - wrong GW.EXE version?", off);
    int32_t rel = (int32_t)((uintptr_t)target - (uintptr_t)(p + 5));
    p[0] = 0xe8;
    memcpy(p + 1, &rel, 4);
    memset(p + 5, 0x90, (size_t)(len - 5));
}

static void strip_install(void)
{
    /* PutThingInBucket: cmp $-40, ebx; jl <cull> */
    static const uint8_t cull[] = {0x83, 0xfb, 0xd8, 0x0f, 0x8c};
    int32_t rel;
    memcpy(&rel, CODE(0x68b7b), 4);
    map_cull_target = (uint32_t)(uintptr_t)CODE(0x68b7f) + (uint32_t)rel;
    uint8_t c9[9];
    memcpy(c9, cull, 5);
    memcpy(c9 + 5, &rel, 4);
    patch_call(0x68b76, map_stub_cull, c9, 9);
    /* DrawMapSprites: movswl 2(ecx), edx; call *0x24(ebp)  (two copies) */
    static const uint8_t d1[] = {0x0f, 0xbf, 0x51, 0x02, 0xff, 0x55, 0x24};
    patch_call(0x693b9, map_stub_draw_ebp, d1, sizeof d1);
    patch_call(0x693e8, map_stub_draw_ebp, d1, sizeof d1);
    /* StaticSetZones: movswl 2(esi), edx; movswl ax, ebx; mov ecx, eax; call *0x24(edi) */
    static const uint8_t d2[] = {0x0f, 0xbf, 0x56, 0x02, 0x0f, 0xbf, 0xd8, 0x89, 0xc8, 0xff, 0x57, 0x24};
    patch_call(0x69252, map_stub_draw_edi, d2, sizeof d2);
    /* StaticSetZones: movswl 0x11d1(ebp), edx; call *0x24(ecx) */
    static const uint8_t d3[] = {0x0f, 0xbf, 0x95, 0xd1, 0x11, 0x00, 0x00, 0xff, 0x51, 0x24};
    patch_call(0x69171, map_stub_draw_sel, d3, sizeof d3);
    /* the inlined IsOnScreen tests: let x < 0 through in the strip */
    for (unsigned i = 0; i < sizeof on_screen / sizeof on_screen[0]; i++) {
        uint32_t mov = on_screen[i][0] - 1, cmp = on_screen[i][1] - 1;
        uint8_t *m = (uint8_t *)CODE(mov);
        /* the x >= 0 test: the last `test eax, eax` (85 c0) before the mov */
        uint32_t t = mov;
        while (t > mov - 24 && !(((uint8_t *)CODE(t))[0] == 0x85 && ((uint8_t *)CODE(t))[1] == 0xc0)) t--;
        if (t == mov - 24)
            gw_fatal("map sprites: no x test before %06x", mov);
        ((uint8_t *)CODE(t))[0] = 0x39;                      /* cmp eax, eax: jl never taken */
        uint8_t xm[5] = {m[0]};
        memcpy(xm + 1, &map_os_w, 4);
        if (m[0] != 0xbb && m[0] != 0xba)
            gw_fatal("map sprites: unexpected code at %06x", mov);
        patch_call(mov, m[0] == 0xbb ? (void *)map_os_x_ebx : (void *)map_os_x_edx, xm, 5);
        uint8_t ym[5] = {0x3d};
        memcpy(ym + 1, &map_os_h, 4);
        patch_call(cmp, map_os_y, ym, 5);
    }

    /* Ethereal::DrawDeathRay (0x79f, 0x841) and DrawZoneBeam (0xda6, 0xe79):
     * `mov leftEdge, %ax` before setup_vecs(WScreen + leftEdge, ...) and the
     * refresh marking (0x64e40). Their only caller, Ethereal::DrawOnMap, is a
     * thing Draw (vtable), so in a strip pass x is already screen-absolute
     * and the ship beam's ground ring was drawn leftEdge too far right. */
    {
        extern char map_view_left_ax[];
        map_left_edge_ptr = g_data_base + 0x6cd8d;
        uint8_t le[6] = {0x66, 0xa1};
        memcpy(le + 2, &map_left_edge_ptr, 4);
        static const uint32_t sites[] = {0x79f, 0x841, 0xda6, 0xe79};
        for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++)
            patch_call(sites[i], map_view_left_ax, le, 6);
    }

    /* overlays in the map view window: also drawn in the strip */
    extern char wct_map_sprite_draw0[], wct_map_sprite_draw1[];
    static const uint8_t spr0[] = {0x51, 0x56, 0x57, 0x55, 0x81, 0xec, 0x8c, 0x00, 0x00, 0x00};
    static const uint8_t spr1[] = {0x56, 0x57, 0x55, 0x81, 0xec, 0xb8, 0x00, 0x00, 0x00};
    orig_sprite_draw[0] = hook_wrap(0x88fb0, wct_map_sprite_draw0, sizeof spr0, spr0, sizeof spr0);
    orig_sprite_draw[1] = hook_wrap(0x89a20, wct_map_sprite_draw1, sizeof spr1, spr1, sizeof spr1);
    extern char wct_map_sprite_draw2[];
    static const uint8_t spr2[] = {0x56, 0x57, 0x55, 0x81, 0xec, 0xdc, 0x00, 0x00, 0x00};
    orig_sprite_draw[2] = hook_wrap(0x804e0, wct_map_sprite_draw2, sizeof spr2, spr2, sizeof spr2);

    /* their graphics window (leftEdge, 0, W - leftEdge, H) */
    hook_call(0x69121, wct_map_strip_window, 0x86338);
    hook_call(0x69341, wct_map_strip_window, 0x86338);
    extern char wct_map_strip_clip[];
    hook_call(0x6935c, wct_map_strip_clip, 0x5ee60);
    /* A building's own Draw (the 0x75xxx thing drawer) sets absolute windows
     * at leftEdge: (leftEdge, 0, W - leftEdge, rows) to clip a building that
     * is rising out of the ground or sinking, then (leftEdge, 0, W, H) to
     * restore. Inside a strip pass that moved every later sprite right by
     * leftEdge (bugs.md: monolith spawn, building destroyed). */
    extern char wct_map_strip_window_thing[];
    static const uint32_t thing_windows[] = {0x753f0, 0x754c7, 0x75f76, 0x760bc};
    for (unsigned i = 0; i < sizeof thing_windows / sizeof thing_windows[0]; i++)
        hook_call(thing_windows[i], wct_map_strip_window_thing, 0x86338);
    /* ...and the rising building's clip height is capped at row 479 */
    patch32(0x75f59, 479, (uint32_t)(map_os_h - 1));
    patch32(0x75f60, 479, (uint32_t)(map_os_h - 1));
}

static void patch16_data(uint32_t off, uint16_t expect, uint16_t value)
{
    if (D16(off) != expect)
        gw_fatal("map sprites: data at %06x: expected %04x, found %04x - wrong GW.EXE version?",
                 off, expect, D16(off));
    D16(off) = value;
}

/* refresh_HR (20 x 15 dirty cells at data 0x9cbf8) moves to the bigger
 * table in ER mapdisp.cpp: the sprite drawers index it by screen position,
 * which past 480 rows runs over lbScreenDirectAccessActive (0x9cd2c) and the
 * mouse handler's remainders (0x9ce24: the pointer jumped to the bottom edge
 * when zoomed out). Sites: (code offset, data offset it addresses). The data
 * offset is 0x9cbf8 (cell 0), 0x9cbf7 (cell - 1, 1-based column) or 0x9cbe4
 * (the row above); the 0x9cbf8 immediates start the 300-byte clears. */
extern unsigned char refresh_HR[];
#define REFRESH_HR_V11 0x9cbf8
static void refresh_hr_relocate(void)
{
    static const uint32_t sites[][2] = {
        {0x5640, 0x9cbf8}, {0x5961, 0x9cbf8}, {0x79a0, 0x9cbf8}, {0xc9c9, 0x9cbf8}, {0xcb02, 0x9cbf8},
        {0xcfab, 0x9cbf8}, {0xd3b1, 0x9cbf7}, {0x10ec6, 0x9cbf8}, {0x10f58, 0x9cbf8}, {0x54f1e, 0x9cbf8},
        {0x54f26, 0x9cbf8}, {0x5501a, 0x9cbf8}, {0x68702, 0x9cbf7}, {0x687fa, 0x9cbf7}, {0x6c50c, 0x9cbf8},
        {0x6c526, 0x9cbe4}, {0x6c54b, 0x9cbe4}, {0x6c566, 0x9cbf8}, {0x6c741, 0x9cbf7}, {0x6c752, 0x9cbf8},
        {0x73929, 0x9cbf7}, {0x7a9f0, 0x9cbf8}, {0x7aa08, 0x9cbf8}, {0x7acae, 0x9cbf8}, {0x7acce, 0x9cbf8},
        {0x82e8f, 0x9cbf8}, {0x8373c, 0x9cbf8}, {0x89231, 0x9cbf8}, {0x89262, 0x9cbf8}, {0x89cb4, 0x9cbf8},
        {0x89ce6, 0x9cbf8}, {0x8a845, 0x9cbf8}, {0x8a865, 0x9cbf8}, {0x8b087, 0x9cbf8}, {0x8b0a7, 0x9cbf8},
        {0x8b893, 0x9cbf8}, {0x8b8b3, 0x9cbf8}, {0x8c1ca, 0x9cbf8}, {0x8c1fc, 0x9cbf8}, {0x8cfed, 0x9cbf8},
        {0x8d02b, 0x9cbf8}, {0x8d9a2, 0x9cbf8}, {0x8d9c2, 0x9cbf8}, {0x8eb96, 0x9cbf8}, {0x8ebb6, 0x9cbf8},
        {0x8fba2, 0x9cbf8}, {0x8fbc1, 0x9cbf8},
    };
    uint32_t table = (uint32_t)(uintptr_t)refresh_HR;
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; i++) {
        uint32_t want = g_data_base + sites[i][1];
        unsigned k;
        for (k = 1; k <= 3; k++)   /* the address follows the opcode / modrm / sib */
            if (*(uint32_t *)CODE(sites[i][0] + k) == want)
                break;
        if (k > 3)
            gw_fatal("refresh_HR: no reference to %05x at %06x - wrong GW.EXE version?",
                     sites[i][1], sites[i][0]);
        *(uint32_t *)CODE(sites[i][0] + k) = table + sites[i][1] - REFRESH_HR_V11;
    }
}

/* The values above that depend on the screen height, as last patched */
static int sized_w, sized_h;

/* MapDisplay::CentreOn (0x68810), used by the specialist keys (a number
 * twice), the radar and the messages: the camera tile (win) becomes the
 * target tile minus (12 + h, 2 + h), h = the ground height in tiles. One
 * win.x step moves the view by (32, 16) px and one win.y step by (-32, 16),
 * so (12, 2) puts the target at pixel (320, 224) of the view: the middle of
 * 640 x 480. On a bigger canvas the target ended up above and to the left of
 * the middle. The two constants (imm8 at 0x6883d and 0x6884b) become the
 * whole-tile steps that come nearest to the canvas middle. */
static uint8_t centre_a = 12, centre_b = 2;

/* The level's start view: the level setup centres the view on the player's
 * start (CentreOn at turn 0) before the level interface is plugged in, so
 * with the canvas the previous level (or the install, the largest canvas)
 * left. vga.c then sets the level's 1x canvas and the start was far off the
 * middle (bottom right). The turn-0 target is kept and centred on again once
 * the level canvas is set (map_start_recentre). */
static void *orig_centre;
static uint32_t start_pos;
static int start_pending;
uint32_t map_centre_on(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t map_centre_on(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (a == g_data_base + MAP_DISPLAY && D32(0x17472) == 0) {   /* the turn */
        start_pos = d;
        start_pending = 1;
    }
    return wc_call(orig_centre, a, d, b, c);
}

/* vga.c, the level interface plugged in with its canvas set */
void map_start_recentre(void);
void map_start_recentre(void)
{
    if (start_pending && orig_centre) {
        wc_call(orig_centre, g_data_base + MAP_DISPLAY, start_pos, 0, 0);
        gw_log("level start: view centred again for the %dx%d canvas", map_os_w, map_os_h);
    }
    start_pending = 0;
}

static void centre_patch(int width, int height)
{
    double dx = width / 2.0 - 320, dy = height / 2.0 - 240;
    int best_a = 12, best_b = 2;
    double best = 1e30;
    double fa = 12 + (dx / 32 + dy / 16) / 2, fb = 2 + (dy / 16 - dx / 32) / 2;
    for (int a = (int)fa - 1; a <= (int)fa + 2; a++)
        for (int b = (int)fb - 2; b <= (int)fb + 2; b++) {
            double ex = (a - 12) * 32.0 - (b - 2) * 32.0 - dx;
            double ey = (a - 12) * 16.0 + (b - 2) * 16.0 - dy;
            double e = ex * ex + ey * ey;
            if (e < best) { best = e; best_a = a; best_b = b; }
        }
    uint8_t *pa = (uint8_t *)CODE(0x6883d), *pb = (uint8_t *)CODE(0x6884b);
    if (*pa != centre_a || *pb != centre_b || pa[-2] != 0x80 || pb[-1] != 0x04)
        gw_fatal("map sprites: CentreOn code at 0x6883b differs - wrong GW.EXE version?");
    *pa = centre_a = (uint8_t)best_a;
    *pb = centre_b = (uint8_t)best_b;
}

/* The level canvas changed size (map zoom). A thing below the screen goes
 * into the last bucket with yDev = sy - H (H = the current screen height)
 * and is drawn at that bucket's row + yDev: with the bucket still at the
 * install height - 1, a sprite drawn up from a base below the screen (the
 * ship over its beam) was drawn at the wrong height, off the screen when
 * the canvas was smaller. */
void map_sprites_resize(int width, int height)
{
    if (!sized_h)
        return;                              /* not installed (GWPORT_NO_ER) */
    int buckets = height < 480 ? 480 : height;
    if (buckets > MAX_BUCKETS)
        buckets = MAX_BUCKETS;
    if (buckets == sized_h && width == sized_w)
        return;
    centre_patch(width, height);
    uint32_t md = g_data_base + MAP_DISPLAY;
    static const uint32_t end_sites[] = {0x691af, 0x6937e};
    for (unsigned i = 0; i < sizeof end_sites / sizeof end_sites[0]; i++)
        patch32(end_sites[i], (uint32_t)(uintptr_t)(map_buckets + sized_h) - md,
                  (uint32_t)(uintptr_t)(map_buckets + buckets) - md);
    patch32(0x68c3d, (uint32_t)(sized_h - 1), (uint32_t)(buckets - 1));
    patch32(0x692f7, (uint32_t)sized_h, (uint32_t)buckets);
    patch32(0x694e7, (uint32_t)sized_h, (uint32_t)buckets);
    patch32(0x692fc, (uint32_t)sized_w, (uint32_t)width);
    patch32(0x694ec, (uint32_t)sized_w, (uint32_t)width);
    sized_w = width;
    sized_h = buckets;
}

/* MapDisplay::bucketThings: PutThingInBucket takes one 10-byte entry per
 * thing in view from a pool of 256 at md+0x3b (count at +0x11bb, limit
 * 0x100 at 0x68b55) and drops the rest. On a big canvas (0.5x zoom) there
 * are more plants than that, so about half of them were not drawn, and
 * which ones changed as the view scrolled. The pool moves here: the
 * entries link by 16-bit index (-1 = none), so only its base and the limit
 * change. Same sites as GWRecomp's draw-list pool. */
#define MAP_POOL_MAX 8192
static uint8_t map_pool_mem[MAP_POOL_MAX * 10];
uint32_t map_pool;

static void map_pool_install(void)
{
    extern char map_pool_a[], map_pool_b[], map_pool_c[], map_pool_d[], map_pool_e[];
    map_pool = (uint32_t)(uintptr_t)map_pool_mem;
    patch32(0x68b56, 0x100, MAP_POOL_MAX);
    static const uint8_t a[] = {0x8d, 0x72, 0x3b, 0x66, 0x89, 0x9a, 0xbb, 0x11, 0x00, 0x00};
    patch_call(0x68bfc, map_pool_a, a, sizeof a);
    static const uint8_t b[] = {0x8b, 0x4c, 0x24, 0x08, 0x8b, 0x44, 0x24, 0x14, 0x83, 0xc1, 0x3b};
    patch_call(0x68c5c, map_pool_b, b, sizeof b);
    static const uint8_t c[] = {0x8b, 0x44, 0x24, 0x08, 0x83, 0xc0, 0x3b};
    patch_call(0x68ccc, map_pool_c, c, sizeof c);
    static const uint8_t d[] = {0x8d, 0x45, 0x3b, 0x89, 0x44, 0x24, 0x0c};
    patch_call(0x691a6, map_pool_d, d, sizeof d);
    static const uint8_t e[] = {0x89, 0xf0, 0x83, 0xc0, 0x3b, 0x89, 0x04, 0x24};
    patch_call(0x69373, map_pool_e, e, sizeof e);
}

/* gw_mapxy_to_screenxy (0x55630) and base_mapxy_to_screenxy (0x55810): a
 * map point's screen position relative to the view. The point's offset from
 * the camera (Engine.BaseX/BaseY, the view's top-left tile) is taken as a
 * 16-bit value, so it wraps at +-64 tiles around that corner (the map is
 * 128 tiles round). A 640x480 view spans about 25 tiles; a 0.5x canvas
 * about 67, so points near its bottom or right came out on the far side of
 * the map and were culled (the slot 6 saucer vanished after a small
 * scroll). Outside 640x480 the camera is moved to the view's middle tile
 * for the call and the result moved back by the same number of tiles,
 * which is exact (whole tiles are multiples of 256 before the >> 8). At
 * 640x480 the original runs unchanged. */
#define ENGINE 0x84aa4   /* XStep, YStep, BaseX (+8), BaseY (+0xc) */
static void *orig_project, *orig_project_base;

static uint32_t project(void *orig, uint32_t psx, uint32_t psy, uint32_t x, uint32_t y)
{
    int32_t w = (int32_t)D32(0x9ca78), h = (int32_t)D32(0x9ca7c);
    int32_t xs = (int32_t)D32(ENGINE), ys = (int32_t)D32(ENGINE + 4);
    if ((w <= 640 && h <= 480) || xs <= 0 || ys <= 0)
        return wc_call(orig, psx, psy, x, y);
    /* the canvas middle in tiles along map x (u) and map y (v):
     * sx = (u - v) * xs, sy = (u + v) * ys per tile */
    int32_t a = w * 128 / xs, b = h * 128 / ys;   /* 256 * (w/2) / xs, 256 * (h/2) / ys */
    int32_t ku = (a + b) / 256, kv = (b - a) / 256;
    uint16_t bx = D16(ENGINE + 8), by = D16(ENGINE + 12);
    D16(ENGINE + 8) = (uint16_t)(bx + ku);
    D16(ENGINE + 12) = (uint16_t)(by + kv);
    uint32_t r = wc_call(orig, psx, psy, x, y);
    D16(ENGINE + 8) = bx;
    D16(ENGINE + 12) = by;
    *(int32_t *)(uintptr_t)psx += (ku - kv) * xs;
    *(int32_t *)(uintptr_t)psy += (ku + kv) * ys;
    return r;
}

uint32_t map_project(uint32_t psx, uint32_t psy, uint32_t x, uint32_t y);
uint32_t map_project(uint32_t psx, uint32_t psy, uint32_t x, uint32_t y)
{
    return project(orig_project, psx, psy, x, y);
}

uint32_t map_project_base(uint32_t psx, uint32_t psy, uint32_t x, uint32_t y);
uint32_t map_project_base(uint32_t psx, uint32_t psy, uint32_t x, uint32_t y)
{
    return project(orig_project_base, psx, psy, x, y);
}

static void project_install(void)
{
    extern char wct_map_project[], wct_map_project_base[];
    static const uint8_t p0[] = {0x56, 0x57, 0x55, 0x83, 0xec, 0x34};
    static const uint8_t p1[] = {0x56, 0x57, 0x55, 0x89, 0xc6};
    orig_project = hook_wrap(0x55630, wct_map_project, sizeof p0, p0, sizeof p0);
    orig_project_base = hook_wrap(0x55810, wct_map_project_base, sizeof p1, p1, sizeof p1);
}

void map_sprites_install(int width, int height)
{
    refresh_hr_relocate();
    const char *off = getenv("GWPORT_NO_ER");
    if (off && *off && *off != '0')
        return;
    int buckets = height < 480 ? 480 : height;
    if (buckets > MAX_BUCKETS)
        gw_fatal("map sprites: screen height %d over %d", height, MAX_BUCKETS);
    uint32_t md = g_data_base + MAP_DISPLAY;
    map_pool_install();
    project_install();
    centre_patch(width, height);
    extern char wct_map_centre_on[];
    static const uint8_t centre_pro[] = {0x53, 0x51, 0x56, 0x83, 0xec, 0x18};
    orig_centre = hook_wrap(0x68810, wct_map_centre_on, sizeof centre_pro, centre_pro, sizeof centre_pro);

    /* md-relative displacements of buckets[]: PutThingInBucket (5),
     * StaticSetZones and DrawMapSprites (start of their walk) */
    static const uint32_t base_sites[] = {0x68c7f, 0x68cc8, 0x68d19, 0x68d4d, 0x68d7f, 0x6919b, 0x6936b};
    for (unsigned i = 0; i < sizeof base_sites / sizeof base_sites[0]; i++)
        patch32(base_sites[i], MD_BUCKETS, (uint32_t)(uintptr_t)map_buckets - md);
    /* end of the walk in StaticSetZones (lea) and DrawMapSprites (add) */
    static const uint32_t end_sites[] = {0x691af, 0x6937e};
    for (unsigned i = 0; i < sizeof end_sites / sizeof end_sites[0]; i++)
        patch32(end_sites[i], MD_BUCKETS_END, (uint32_t)(uintptr_t)(map_buckets + buckets) - md);
    /* PutThingInBucket: bucket for things below the screen */
    patch32(0x68c3d, 479, (uint32_t)(buckets - 1));
    /* clip window reset to the whole screen */
    patch32(0x692f7, 480, (uint32_t)height);
    patch32(0x692fc, 640, (uint32_t)width);
    patch32(0x694e7, 480, (uint32_t)height);
    patch32(0x694ec, 640, (uint32_t)width);
    sized_w = width;
    sized_h = buckets;

    for (unsigned i = 0; i < sizeof on_screen / sizeof on_screen[0]; i++) {
        patch32(on_screen[i][0], 640, (uint32_t)width);
        patch32(on_screen[i][1], 480, (uint32_t)height);
    }
    /* The planetside gadget table (data 0x65b8, the creature circles of the
     * panel follow it) starts with a full-screen gadget, id 5: the map.
     * Clicks, the building ghost and the walk-target flag need the pointer
     * inside it. */
    patch16_data(0x65c0, 640, (uint16_t)width);
    patch16_data(0x65c2, 480, (uint16_t)height);

    /* the overlay drawer after 0x54739: clip window (640 - leftEdge) x 480
     * while drawing, then reset to 640 x 480 */
    patch32(0x54769, 640, (uint32_t)width);
    patch32(0x54770, 480, (uint32_t)height);
    patch32(0x54813, 640, (uint32_t)width);
    patch32(0x5480e, 480, (uint32_t)height);

    /* the panel's building menu (0x10265): clip window (55, 165, 640, 480)
     * while drawing, then reset to 640 x 480 at 0x10459. That reset clipped
     * the "LEVEL COMPLETE. PRESS RETURN" message drawn later at x = 640. */
    patch32(0x10266, 480, (uint32_t)height);
    patch32(0x1026b, 640, (uint32_t)width);
    patch32(0x1045a, 480, (uint32_t)height);
    patch32(0x1045f, 640, (uint32_t)width);
    /* The other 640 / 480 arguments of 0x5ee60 (0x5ee60 clamps to the
     * graphics screen, so these are no-ops on 640x480 screens). Untested:
     * 0x62056 (444, 0, 58, 480), a column in an unidentified screen;
     * 0x84e64 / 0x84e70 (0, 0, 640, 480), unidentified, looks like level
     * setup (the 0x9a908 call between keeps ecx). */
    patch32(0x62057, 480, (uint32_t)height);
    patch32(0x84e65, 480, (uint32_t)height);
    patch32(0x84e71, 640, (uint32_t)width);

    map_os_w = width;
    map_os_h = height;
    if (height > 480)
        strip_install();
}

/* The patches assume the map display is the global object. */
void map_sprites_check(const void *md)
{
    if ((uintptr_t)md != g_data_base + MAP_DISPLAY)
        gw_fatal("map sprites: MapDisplay at %p, expected the global at data %06x", md, MAP_DISPLAY);
}
