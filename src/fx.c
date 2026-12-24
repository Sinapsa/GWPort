/* Presentation effects: animated water and GOOP (adapted from GWRecomp's
 * water_effects, gwrecomp/tests/test_ifctitle_creature_probe.c fx_row).
 *
 * Runs on the picture LbScreenPresent shows (lbScreenView.effects), never on
 * the game's memory. Only ground pixels change: a pixel is ground when it
 * equals the terrain-only picture at that place, i.e. b_screen (the map
 * torus the view is copied from, see MapDisplay::FragCopyBScreenToWScreen)
 * for x >= leftEdge, and DrawUnderPanel's band for the strip under the side
 * panel. So units, buildings, the building ghost, the panel and text keep
 * their exact pixels.
 *
 * Palette ranges from GWRecomp (mission 1): sea 51..70 (dark teal), GOOP
 * 7..44 (blue-violet); an index only takes part while the palette still
 * gives it that hue. The phase is anchored to the world (the view's
 * position win), so the waves stay put on the sea while the camera moves.
 *
 * Shore waves (GOALS "Visual effects"): along the coast, foam lines roll in
 * towards the land, in overlapping segments that each start at their own
 * time (foam()). They need the distance to land and to the sea's own
 * colours; those are kept for the whole level in world coordinates (the
 * level is a 128 x 128 tile torus: a frame pixel (x, y) is the world pixel
 * (32 (win.x - win.y) + x, 16 (win.x + win.y) + y), repeating every
 * (4096, 2048) and (-4096, 2048)), filled in from the terrain picture as it
 * is seen and recomputed only in the tiles where it changed (world maps,
 * below). Scrolling and in-between pictures cost nothing there.
 *
 * Layers (fx_layers, GWPORT_WATER_LAYERS = a hex mask; the launcher and
 * Numpad 1 / 2 / 3 switch them in three groups, fx_toggle_group): ripples, glints, foam crests on the
 * water, the foam's noise texture, GOOP shine. (A surf layer on the sand by
 * the sea was dropped: it cost the most and showed little.)
 *
 * GWPORT_WATER_FX=0 starts with it off (all three launcher options off); Numpad 0 turns it
 * on and off while playing (hotkeys.c). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL3/SDL.h>

#include "er.h"
#include "game.h"
#include "trap.h"
#include "pool.h"

#define CURRENT_IFC 0x157e8
#define PENDING_IFC 0x157ec
#define IFC_LEVEL   0x85e9a
#define B_SCREEN    0x14ca0
#define PANEL_ROWS  480        /* the side panel's height; the strip is below */

/* ER MapDisplay::Draw (EngineRewrite bio/src/mapdisp.cpp) */
extern int32_t map_fx_scroll_x, map_fx_scroll_y, map_fx_left, map_fx_win_x, map_fx_win_y;
extern uint32_t map_fx_frame;
extern uint8_t *map_fx_band;

enum { FX_NONE, FX_WATER, FX_GOOP };
static uint8_t kind_of[256];
static uint8_t is_land[256];      /* for the shore: not sea-like (bluish) and not the black void */
static uint32_t last_lut[256];
static unsigned lut_gen, maps_gen;   /* change counters, for the picture cache */
static int lut_ok;
static int16_t sin_tab[1024];      /* sin * 4096, 1024 steps per turn */

enum { L_RIPPLE = 1, L_GLINT = 2, L_FOAM = 4, L_NOISE = 8, L_GOOP = 16, L_ALL = 31 };
static int fx_layers = L_ALL;
static double fx_cost_ms;   /* smoothed time per picture */
static double fx_max_ms;    /* the longest since the fps log took it */
static int fx_slow_n, fx_n; /* passes over 8 ms, all passes (fps log) */

#define S(p) ((int)sin_tab[(unsigned)(p) & 1023u])

/* The level's terrain bank (DATA\B32A..D.DAT, picked by the level's planet
 * class, loaded at 0x4d6b1 into the buffer at [0x14c8c]): 256 x 640 texels,
 * its first 32 x 32 tile is the open sea. Worlds A and D have a teal sea
 * (51..70), B and C a dark green one (209..214); the green texels shade to
 * 209..213 and, darker, to the teal 51/52. green_sea(): the bank's sea tile
 * is mostly green. */
#define TEX_BANK 0x14c8c
static int green_sea(void)
{
    const uint8_t *bank = (const uint8_t *)(uintptr_t)D32(TEX_BANK);
    if (!bank) return 0;
    int n = 0;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) n += bank[y * 256 + x] >= 209 && bank[y * 256 + x] <= 214;
    return n > 512;
}

static int fx_green;   /* this level's sea is green (worlds B and C) */
/* the sea's texture has land-coloured texels: the green seas' dark shades
 * (FADE), and world D's olive streaks (118, 119, 71, 121: a ninth of its
 * sea tile, shaded into the land's 71..74, 104, 175) */
static int fx_specks;
static uint8_t is_dark[256];
static uint8_t is_ground[256];   /* not the sea's colours and not the void: land, rock, GOOP */

/* the bank's sea tile has more than 2 % texels the classes call land */
static int sea_specks(void)
{
    const uint8_t *bank = (const uint8_t *)(uintptr_t)D32(TEX_BANK);
    if (!bank) return 0;
    int n = 0;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++) n += is_land[bank[y * 256 + x]];
    return n > 20;
}

static void classify(const uint32_t *lut)
{
    static int last_green = -1;
    static const uint8_t *last_bank;
    const uint8_t *bank = (const uint8_t *)(uintptr_t)D32(TEX_BANK);
    int green = fx_green = green_sea();
    if (lut_ok && green == last_green && bank == last_bank && !memcmp(last_lut, lut, sizeof last_lut)) return;
    last_green = green;
    last_bank = bank;
    memcpy(last_lut, lut, sizeof last_lut);
    lut_ok = 1;
    lut_gen++;
    for (int k = 0; k < 256; k++) {
        int r = (lut[k] >> 16) & 255, g = (lut[k] >> 8) & 255, b = lut[k] & 255;
        uint8_t t = FX_NONE;
        if (k >= 51 && k <= 70 && b >= r && g >= r && g + b > 2 * r) t = FX_WATER;   /* teal sea */
        else if (green && k >= 209 && k <= 214 && g > r && g > b) t = FX_WATER;     /* green sea */
        else if (k >= 7 && k <= 44 && b > r && b + 8 >= g) t = FX_GOOP;            /* blue-violet GOOP */
        kind_of[k] = t;
        /* sea-like: the teal sea and the navy fade into the void past the
         * map's edge; grey rock (r = b) and GOOP stay land */
        is_land[k] = t != FX_WATER && r + g + b >= 24 && (t == FX_GOOP || b <= r + 8);
        is_dark[k] = r + g + b < 0x90;
        is_ground[k] = t != FX_WATER && r + g + b >= 24;
    }
    int sp = green || sea_specks();
    if (sp != fx_specks) gw_log("fx: sea %s, land-coloured specks in its texture: %s", green ? "green" : "teal", sp ? "yes" : "no");
    fx_specks = sp;
}

/* the terrain-only picture's pixel at screen (x, y), or -1 where there is none */
static const uint8_t *ring;
static const uint8_t *band;
static int fw, fh, left, sx0, sy0;
/* an in-between picture (zoom.c zoom_tween) is the frame moved by this: the
 * frame's pixel (x, y) is shown at (x + fx_shift_x, y + fx_shift_y) */
int fx_shift_x, fx_shift_y;

static inline int terrain(int x, int y)
{
    x -= fx_shift_x;
    y -= fx_shift_y;
    if (x < 0 || x >= fw || y < 0 || y >= fh) return -1;
    if (x >= left) {
        int bx = x - left + sx0;
        if (bx >= fw) bx -= fw - left;
        int by = y + sy0;
        if (by >= fh) by -= fh;
        return ring[by * fw + bx];
    }
    if (band && y >= PANEL_ROWS) return band[(y - PANEL_ROWS) * fw + x];
    return -1;
}

/* the terrain row y for x = 0..w-1 into out (-1 where there is none):
 * terrain() for a whole row, with the ring's wrap done once */
static void terrain_row(int y, int16_t *out, int w)
{
    int sy = y - fx_shift_y;
    for (int x = 0; x < w; x++) out[x] = -1;
    if (sy < 0 || sy >= fh) return;
    /* screen x maps to frame x = x - fx_shift_x */
    int x0 = fx_shift_x > 0 ? fx_shift_x : 0;            /* first screen x with frame x >= 0 */
    int x1 = fw + fx_shift_x < w ? fw + fx_shift_x : w;   /* past the last */
    if (band && sy >= PANEL_ROWS) {
        const uint8_t *b = band + (size_t)(sy - PANEL_ROWS) * fw;
        int e = left + fx_shift_x < x1 ? left + fx_shift_x : x1;
        for (int x = x0; x < e; x++) out[x] = b[x - fx_shift_x];
    }
    int by = sy + sy0;
    if (by >= fh) by -= fh;
    const uint8_t *r = ring + (size_t)by * fw;
    int xs = left + fx_shift_x > x0 ? left + fx_shift_x : x0;
    for (int x = xs; x < x1; x++) {
        int bx = x - fx_shift_x - left + sx0;
        if (bx >= fw) bx -= fw - left;
        out[x] = r[bx];
    }
}

static inline uint32_t scale_rgb(uint32_t p, int q)   /* q / 4096 */
{
    int r = (int)((p >> 16) & 255u) * q / 4096, g = (int)((p >> 8) & 255u) * q / 4096, b = (int)(p & 255u) * q / 4096;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* World maps, half resolution: map pixel (X, Y) is world pixel (2X, 2Y),
 * X 0..4095, Y 0..1023 (the torus' 8192 x 2048 cell, see the top):
 *   wcls   what the terrain there is: 1 land, 2 the sea's own colours, 0
 *          neither or not seen yet (the void, the fog);
 *   wshore distance to land (most of the 3 x 3 around is land), in screen
 *          half pixels: a map column 4, a row 8 (the view is squashed 2:1),
 *          a diagonal 9; 255 past 48;
 *   wsea   the same to the sea's colours.
 * Each new game frame the visible terrain is classified at half resolution
 * and compared; a change marks the 32 x 32 tiles within 13 map pixels dirty,
 * and dirty tiles are recomputed (at most TILE_BUDGET a frame) with a margin
 * of 13: exact, because a distance up to 48 never reaches farther (12
 * columns) and neighbouring cells differ by at most 9, so a 4-cell average
 * below 24 never involves a cell past 48. */
#define WM_W 4096
#define WM_H 1024
#define TILE 32
#define TILES_X (WM_W / TILE)
#define TILES_Y (WM_H / TILE)
#define MARGIN 13
#define CAP 48
#define TILE_BUDGET 256
#define SHORE_FAR 24   /* half pixels: 12 px */
#define MIN(a, b) ((a) < (b) ? (a) : (b))
static uint8_t *wcls, *wshore, *wsea;
static uint8_t tile_dirty[TILES_X * TILES_Y];
static uint16_t dirty_list[TILES_X * TILES_Y];   /* this frame's tiles to update */
static int dirty_n, dirty_scan;
static int maps_key[3];      /* canvas w, h, left: a new canvas starts the maps again */
static int maps_valid;       /* the maps hold this level */
static uint32_t classified_frame;

/* chamfer distance from the 0 pixels: ca a column, cb a row, cc a diagonal
 * step; two passes; capped at 255 */
static void chamfer(uint8_t *buf, int w, int h, int ca, int cb, int cc)
{
    for (int y = 0; y < h; y++) {
        uint8_t *d = buf + (size_t)y * w, *u = y ? d - w : NULL;
        for (int x = 0; x < w; x++) {
            int v = d[x];
            if (!v) continue;
            if (x) v = MIN(v, d[x - 1] + ca);
            if (u) {
                v = MIN(v, u[x] + cb);
                if (x) v = MIN(v, u[x - 1] + cc);
                if (x + 1 < w) v = MIN(v, u[x + 1] + cc);
            }
            d[x] = (uint8_t)MIN(v, 255);
        }
    }
    for (int y = h - 1; y >= 0; y--) {
        uint8_t *d = buf + (size_t)y * w, *b = y + 1 < h ? d + w : NULL;
        for (int x = w - 1; x >= 0; x--) {
            int v = d[x];
            if (!v) continue;
            if (x + 1 < w) v = MIN(v, d[x + 1] + ca);
            if (b) {
                v = MIN(v, b[x] + cb);
                if (x + 1 < w) v = MIN(v, b[x + 1] + cc);
                if (x) v = MIN(v, b[x - 1] + cc);
            }
            d[x] = (uint8_t)MIN(v, 255);
        }
    }
}

/* a map row: any Y gives the row and the X offset that come with it */
static inline void map_row(int Y, int *row, int *xoff)
{
    Y &= 2 * WM_H - 1;   /* (0, 2048) map pixels is a period */
    if (Y >= WM_H) { *row = Y - WM_H; *xoff = -WM_W / 2; }   /* minus (2048, 1024) */
    else { *row = Y; *xoff = 0; }
}

static inline size_t map_index(int X, int Y)
{
    int row, xo;
    map_row(Y, &row, &xo);
    return (size_t)row * WM_W + (size_t)((X + xo) & (WM_W - 1));
}

/* flags only (several threads may mark at once); maps_update collects */
static void mark_dirty(int X, int Y)
{
    int row, xo;
    map_row(Y, &row, &xo);
    int tx = ((X + xo) & (WM_W - 1)) / TILE, ty = row / TILE;
    tile_dirty[ty * TILES_X + tx] = 1;
}

static int maps_alloc(void)
{
    if (wcls) return 1;
    size_t n = (size_t)WM_W * WM_H;
    wcls = malloc(n);
    wshore = malloc(n);
    wsea = malloc(n);
    if (!wcls || !wshore || !wsea) {
        free(wcls); free(wshore); free(wsea);
        wcls = wshore = wsea = NULL;
        return 0;
    }
    return 1;
}

static void maps_clear(void)
{
    size_t n = (size_t)WM_W * WM_H;
    memset(wcls, 0, n);
    memset(wshore, 255, n);
    memset(wsea, 255, n);
    memset(tile_dirty, 0, sizeof tile_dirty);
}

/* recompute the distances of one tile */
static void tile_update(int t)
{
    enum { R = TILE + 2 * MARGIN };
    uint8_t cls[R * R], land[R * R], sea[R * R];   /* per thread */
    int X0 = (t % TILES_X) * TILE - MARGIN, Y0 = (t / TILES_X) * TILE - MARGIN;
    for (int y = 0; y < R; y++)
        for (int x = 0; x < R; x++) cls[y * R + x] = wcls[map_index(X0 + x, Y0 + y)];
    /* land: most of the 3 x 3 (6 x 6 screen pixels) is land (the sea's
     * texture has specks of land colours and land has flowers) */
    for (int y = 0; y < R; y++)
        for (int x = 0; x < R; x++) {
            int cnt = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int yy = y + dy < 0 ? 0 : y + dy >= R ? R - 1 : y + dy;
                    int xx = x + dx < 0 ? 0 : x + dx >= R ? R - 1 : x + dx;
                    cnt += cls[yy * R + xx] == 1;
                }
            land[y * R + x] = cnt >= 5 ? 0 : 255;
            sea[y * R + x] = cls[y * R + x] == 2 ? 0 : 255;
        }
    chamfer(land, R, R, 4, 8, 9);
    chamfer(sea, R, R, 4, 8, 9);
    for (int y = MARGIN; y < MARGIN + TILE; y++)
        for (int x = MARGIN; x < MARGIN + TILE; x++) {
            size_t i = map_index(X0 + x, Y0 + y);
            int a = land[y * R + x], b = sea[y * R + x];
            wshore[i] = (uint8_t)(a > CAP ? 255 : a);
            wsea[i] = (uint8_t)(b > CAP ? 255 : b);
        }
}

/* the world position of frame pixel (0, 0); kept positive */
static int base_x, base_y;

/* classify the visible terrain at half resolution (frame coordinates, once
 * per game frame), mark what changed, recompute some dirty tiles */
/* the pool's jobs (below) */
enum { JOB_ROWS, JOB_CLASSIFY, JOB_TILES };
static int pool_run(int kind, int items);
static int cls_w, cls_h;

/* how many of the 16 terrain pixels 3 and 7 px from (x, y) are not land
 * (two rings, so a regular pattern of specks does not see its own) */
static int sea_around(int x, int y)
{
    static const int8_t d[16][2] = { {-3,0},{3,0},{0,-3},{0,3},{-2,-2},{2,-2},{-2,2},{2,2},
                                     {-7,0},{7,0},{0,-7},{0,7},{-5,-5},{5,-5},{-5,5},{5,5} };
    int n = 0;
    for (int i = 0; i < 16; i++) {
        int t = terrain(x + d[i][0], y + d[i][1]);
        n += t >= 0 && !is_land[t];   /* sea, or the darkest sea shades (taken as void) */
        if (i == 3 && n < 2) return n;   /* solid land: stop early */
    }
    return n;
}

/* how many of the same 16 pixels are ground (is_ground: also the bluish
 * stones that are neither land nor sea): world D's grass has specks of the
 * sea's colours and of those stones, each would get a ring of foam */
static int land_around(int x, int y)
{
    static const int8_t d[16][2] = { {-3,0},{3,0},{0,-3},{0,3},{-2,-2},{2,-2},{-2,2},{2,2},
                                     {-7,0},{7,0},{0,-7},{0,7},{-5,-5},{5,-5},{-5,5},{5,5} };
    int n = 0;
    for (int i = 0; i < 16; i++) {
        int t = terrain(x + d[i][0], y + d[i][1]);
        n += t >= 0 && is_ground[t];
        if (i == 3 && n < 2) return n;   /* open sea: stop early */
    }
    return n;
}

/* classify frame rows 32 b .. 32 b + 31 (every other one) into wcls */
static void classify_band(int b, int16_t *trow)
{
    int w = cls_w;
    int y1 = (b + 1) * 32 < cls_h ? (b + 1) * 32 : cls_h;
    for (int y = b * 32 + (base_y & 1); y < y1; y += 2) {
        terrain_row(y, trow, w);
        int Y = (base_y + y) >> 1, row, xo;
        map_row(Y, &row, &xo);
        uint8_t *c = wcls + (size_t)row * WM_W;
        for (int x = (base_x & 1); x < w; x += 2) {
            int tv = trow[x];
            if (tv < 0) continue;   /* nothing drawn there: keep what was seen */
            uint8_t k = is_land[tv] ? 1 : kind_of[tv] == FX_WATER ? 2 : 0;
            /* the sea's texture has specks in land colours (fx_specks):
             * a dark speck with sea on half its sides (any speck: on
             * three quarters) is sea, not an island */
            if (k == 1 && fx_specks && sea_around(x, y) >= (is_dark[tv] ? 8 : 12)) k = 2;
            /* and a sea-coloured or stone speck with ground on three
             * quarters is land */
            else if (k != 1 && is_ground[tv] + (k == 2) && land_around(x, y) >= 12) k = 1;
            int X = (base_x + x) >> 1;
            uint8_t *p = c + ((X + xo) & (WM_W - 1));
            if (*p != k) {
                *p = k;
                mark_dirty(X - MARGIN, Y - MARGIN);
                mark_dirty(X + MARGIN, Y - MARGIN);
                mark_dirty(X - MARGIN, Y + MARGIN);
                mark_dirty(X + MARGIN, Y + MARGIN);
            }
        }
    }
}

/* classify the visible terrain at half resolution (frame coordinates, once
 * per game frame), mark what changed, recompute some dirty tiles; both on
 * all cores */
static void maps_update(int w, int h)
{
    if (!maps_alloc()) return;
    int key[3] = { w, h, left };
    if (!maps_valid || memcmp(key, maps_key, sizeof key)) {
        memcpy(maps_key, key, sizeof key);
        maps_clear();
        maps_gen++;
        maps_valid = 1;
        classified_frame = map_fx_frame - 1;
    }
    if (classified_frame != map_fx_frame) {
        classified_frame = map_fx_frame;
        int sxs = fx_shift_x, sys = fx_shift_y;
        fx_shift_x = fx_shift_y = 0;   /* the frame itself */
        cls_w = w;
        cls_h = h;
        pool_run(JOB_CLASSIFY, (h + 31) / 32);
        fx_shift_x = sxs;
        fx_shift_y = sys;
    }
    /* up to TILE_BUDGET dirty tiles, going round the map */
    dirty_n = 0;
    for (int i = 0; i < TILES_X * TILES_Y && dirty_n < TILE_BUDGET; i++) {
        int t = (dirty_scan + i) & (TILES_X * TILES_Y - 1);
        if (tile_dirty[t]) {
            tile_dirty[t] = 0;
            dirty_list[dirty_n++] = (uint16_t)t;
        }
    }
    if (!dirty_n) return;
    dirty_scan = (dirty_list[dirty_n - 1] + 1) & (TILES_X * TILES_Y - 1);
    pool_run(JOB_TILES, dirty_n);
    maps_gen++;
}

/* reading the maps along a screen row: the distance at world x, averaged
 * over the nearest map pixels (as smooth as per pixel) */
typedef struct { const uint8_t *s0, *s1, *e0, *e1; int xo0, xo1; } MapRow;

static inline void maprow_set(MapRow *m, int wy)
{
    int r0, r1;
    map_row(wy >> 1, &r0, &m->xo0);
    map_row((wy >> 1) + (wy & 1), &r1, &m->xo1);
    m->s0 = wshore + (size_t)r0 * WM_W; m->s1 = wshore + (size_t)r1 * WM_W;
    m->e0 = wsea + (size_t)r0 * WM_W;   m->e1 = wsea + (size_t)r1 * WM_W;
}

static inline int maprow_at(const uint8_t *r0, const uint8_t *r1, const MapRow *m, int wx)
{
    int X = wx >> 1, Xb = X + (wx & 1);
    return (r0[(X + m->xo0) & (WM_W - 1)] + r0[(Xb + m->xo0) & (WM_W - 1)]
            + r1[(X + m->xo1) & (WM_W - 1)] + r1[(Xb + m->xo1) & (WM_W - 1)] + 2) >> 2;
}
/* the nearer map row's cell at world x: a quick test before the average */
static inline int maprow_cell(const uint8_t *r0, const MapRow *m, int wx)
{
    return r0[((wx >> 1) + m->xo0) & (WM_W - 1)];
}
#define SHORE_AT(m, wx) maprow_at((m)->s0, (m)->s1, (m), (wx))
#define SEA_AT(m, wx)   maprow_at((m)->e0, (m)->e1, (m), (wx))

/* a hash of three integers, 0..4095 */
static inline int hash3(int a, int b, int c)
{
    uint32_t h = (uint32_t)a * 0x8da6b343u ^ (uint32_t)b * 0xd8163841u ^ (uint32_t)c * 0xcb1ab31fu;
    h ^= h >> 15; h *= 0x2c1b3c6du; h ^= h >> 12; h *= 0x297a2d39u; h ^= h >> 15;
    return (int)(h & 4095u);
}

/* Shore waves on the colour p at sd half pixels from land: crests every
 * 6 px of distance rolling in (about 0.75 crests a second), fading out to
 * sea. The coast is cut into segments (cells of 40 x 20 world px, every
 * other row shifted): each has its own start (a random phase) and a speed
 * within +-12 %, and reaches half a cell past its own, so neighbours
 * overlap; a pixel shows the strongest of the 2 x 2 nearest. On the crest a noisy
 * texture (a new one for each crest, changing four times a second) breaks
 * the smooth fade into speckled foam. */
#define SEG_W 40
#define SEG_H 20
static uint32_t foam(uint32_t p, int sd, int wx, int wy, int tq)
{
    int jit = S(wx * 3 + wy * 7) / 48;   /* a slightly wavy crest line */
    int best = 0;
    /* the two rows of cells whose centres are nearest, and in each the two
     * nearest cells */
    int yy = wy - SEG_H / 2;
    int cj = (yy >= 0 ? yy : yy - SEG_H + 1) / SEG_H;   /* floor */
    for (int dj = 0; dj <= 1; dj++) {
        int j = cj + dj;
        int ox = (j & 1) * (SEG_W / 2);   /* every other row shifted */
        int xx = wx - ox - SEG_W / 2;
        int ci = (xx >= 0 ? xx : xx - SEG_W + 1) / SEG_W;
        for (int di = 0; di <= 1; di++) {
            int i = ci + di;
            /* distance from the cell's centre, in cells (0.5 at its edge) */
            int cx = i * SEG_W + ox + SEG_W / 2, cy = j * SEG_H + SEG_H / 2;
            int u = abs(wx - cx) * 1024 / SEG_W, v = abs(wy - cy) * 1024 / SEG_H;
            int m = u > v ? u : v;                  /* 0..1024 = 0..1 cell */
            if (m >= 1024) continue;                /* 1 cell: half past the edge */
            int wgt = m <= 512 ? 4096 : (1024 - m) * 8;
            int seed = hash3(i, j, 17);
            int speed = 1024 - 128 + (seed & 255);  /* 0.88 .. 1.12 */
            int ph = sd * 1024 / 12 + tq * 12 * speed / 1024 + seed * 7 + jit;
            int c = S(ph);
            if (c <= 0) continue;
            c = c * c / 4096; c = c * c / 4096;     /* narrow crests */
            int crest = (ph - 256) >> 10;           /* which crest this is */
            if (fx_layers & L_NOISE) {
                int n = hash3(wx, wy, crest * 131 + (tq >> 4));
                c = c * (n * 2 < 4096 ? n * 2 : 4096) / 4096 * 3 / 2;   /* noisy */
                if (c > 4096) c = 4096;
            }
            c = c * wgt / 4096;
            if (c > best) best = c;
        }
    }
    if (!best) return p;
    int fade = (SHORE_FAR - sd) * 4096 / SHORE_FAR;
    int f = best * fade / 4096;                     /* 0..4096 */
    int r = (int)((p >> 16) & 255u), g = (int)((p >> 8) & 255u), b = (int)(p & 255u);
    r += (230 - r) * f / 4096 * 50 / 100;
    g += (240 - g) * f / 4096 * 50 / 100;
    b += (240 - b) * f / 4096 * 50 / 100;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* The pixel loop, the classification and the tile updates run on all cores
 * (pool.c), the loop a band of rows at a time: the smooth option shows up
 * to 120 pictures a second and each gets the effects. Everything a job
 * reads is set before and not changed while it runs. */
static struct {
    uint32_t *dst; int dst_pitch; const unsigned char *src; int w, h; const uint32_t *lut;
    int maps, tq;
    /* the picture cache: the last finished picture (c_old, 32-bit) and its
     * source (s_old); a row of this picture whose source equals the old
     * one moved by (ox, oy) is copied, the rest computed */
    int reuse, ox, oy;
    uint32_t *c_old, *c_new;
    uint8_t *s_old, *s_new;
    /* each row's animation step (rt_old: of the last picture). A pass
     * moves every second row to the new step (parity), alternating, and
     * copies the rest: the work of a new step is spread over two pictures */
    int *rt_old, *rt_new, parity;
} job;
static void effects_rows(int y0, int y1, int16_t *trow);
#define FX_PIECE 64
#define BAND 16
static int16_t *worker_row[POOL_MAX];
static int worker_row_n;

static void fx_item(void *ctx, int b, int thread)
{
    int kind = (int)(intptr_t)ctx;
    int16_t *trow = worker_row[thread];
    if (kind == JOB_ROWS) {
        int y0 = b * BAND;
        effects_rows(y0, y0 + BAND < job.h ? y0 + BAND : job.h, trow);
    } else if (kind == JOB_CLASSIFY)
        classify_band(b, trow);
    else
        tile_update(dirty_list[b]);
}

/* run a job of items on all cores (pool.c); 0 when it could not */
static int pool_run(int kind, int items)
{
    int w = fw;
    if ((size_t)w > (size_t)worker_row_n) {
        for (int i = 0; i < POOL_MAX; i++) {
            free(worker_row[i]);
            worker_row[i] = malloc((size_t)w * sizeof(int16_t));
            if (!worker_row[i]) { worker_row_n = 0; return 0; }
        }
        worker_row_n = w;
    }
    pool_for(items, fx_item, (void *)(intptr_t)kind);
    return 1;
}

/* the picture cache (two of each: last and new) */
static uint32_t *cache_c[2];
static uint8_t *cache_s[2];
static int *cache_t[2];   /* each row's animation step */
static size_t cache_n;
static int cache_cur, cache_valid, cache_key[8], cache_org_x, cache_org_y;

static int cache_alloc(int w, int h)
{
    size_t n = (size_t)w * h;
    if (n <= cache_n) return 1;
    for (int i = 0; i < 2; i++) {
        free(cache_c[i]); free(cache_s[i]); free(cache_t[i]);
        cache_c[i] = malloc(n * 4);
        cache_s[i] = malloc(n);
        cache_t[i] = malloc((size_t)h * sizeof(int));
        if (!cache_c[i] || !cache_s[i] || !cache_t[i]) { cache_n = 0; cache_valid = 0; return 0; }
    }
    cache_n = n;
    cache_valid = 0;
    return 1;
}

#define GRID_DATA 0x1af86
#define TILE_BYTES 14
static void goop_mask_build(int w, int h, int left);
static void effects_run(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut)
{
    int was_valid = cache_valid;
    cache_valid = 0;   /* set again when this picture is finished */
    if (D32(CURRENT_IFC) != g_data_base + IFC_LEVEL || D32(PENDING_IFC) || !map_fx_frame) {
        maps_valid = 0;   /* a new level starts them again */
        return;
    }
    ring = (const uint8_t *)(uintptr_t)D32(B_SCREEN);
    if (!ring || (int32_t)D32(LBD_GFX_W) != w || (int32_t)D32(LBD_GFX_H) != h) return;
    left = map_fx_left;
    sx0 = map_fx_scroll_x;
    sy0 = map_fx_scroll_y;
    if (left < 0 || left >= w || sx0 < left || sx0 >= w || sy0 < 0 || sy0 >= h) return;
    band = map_fx_band;
    fw = w;
    fh = h;

    if (!fx_layers) return;
    classify(lut);
    /* world position of frame pixel (0, 0), kept positive (multiples of the
     * (8192, 0) and (0, 4096) periods added) */
    base_x = 32 * (map_fx_win_x - map_fx_win_y) + 8192 * 4;
    base_y = 16 * (map_fx_win_x + map_fx_win_y) + 4096 * 4;

    if (fx_layers & L_GOOP) goop_mask_build(w, h, left);
    int need_maps = fx_layers & (L_FOAM | L_GOOP);
    if (need_maps) maps_update(w, h);
    uint64_t freq = SDL_GetPerformanceFrequency();
    job.dst = dst; job.dst_pitch = dst_pitch; job.src = src; job.w = w; job.h = h; job.lut = lut;
    job.maps = need_maps && wcls != NULL;
    /* 64 steps a second, shown 32 times a second: pictures in between can
     * be copied from the last one */
    job.tq = (int)((SDL_GetPerformanceCounter() % (freq * 4096u)) * 64u / freq) & ~1;
    static int parity;
    job.parity = parity ^= 1;
    if (!cache_alloc(w, h)) return;
    int org_x = base_x - fx_shift_x, org_y = base_y - fx_shift_y;
    /* not in the key: the step (per row, rt_*) and the world maps' changes
     * (newly seen coast: its rows take it up within two pictures) */
    int key[8] = { w, h, left, (int)(uintptr_t)band, (int)lut_gen, 0, fx_layers | job.maps << 8, 0 };
    job.ox = org_x - cache_org_x;
    job.oy = org_y - cache_org_y;
    job.reuse = was_valid && !memcmp(key, cache_key, sizeof key) && abs(job.ox) < w && abs(job.oy) < h;
    memcpy(cache_key, key, sizeof key);
    cache_org_x = org_x;
    cache_org_y = org_y;
    job.c_old = cache_c[cache_cur]; job.s_old = cache_s[cache_cur]; job.rt_old = cache_t[cache_cur];
    cache_cur ^= 1;
    job.c_new = cache_c[cache_cur]; job.s_new = cache_s[cache_cur]; job.rt_new = cache_t[cache_cur];
    cache_valid = pool_run(JOB_ROWS, (h + BAND - 1) / BAND);
}


/* Where the GOOP shine may go. GOOP is part of the ground texture, not an
 * overlay: the last byte of a map tile (GridTile, 14 bytes, gw_grid at data
 * 0x1af86) is 1 on plain ground and an odd value above 1 where there is
 * GOOP (minerals; plants leave some around them), drawn as blue-violet
 * specks. The snow of the ice worlds uses the same palette entries but
 * mostly lies on plain tiles (bugs.md: shine on the snow of save slot 5).
 * Each frame the GOOP tiles are projected with the game's own map-to-view
 * function (0x55630, with the ground height) and their diamonds (64 x 32
 * px, drawn a quarter larger) are marked here; the shine only goes on
 * GOOP-coloured pixels inside them that are specks (goop_field). */
static uint8_t *goop_mask;
static int goop_mask_n;

static void goop_mask_build(int w, int h, int left)
{
    if ((size_t)w * h > (size_t)goop_mask_n) {
        free(goop_mask);
        goop_mask = malloc((size_t)w * h);
        goop_mask_n = goop_mask ? w * h : 0;
    }
    if (!goop_mask) return;
    memset(goop_mask, 0, (size_t)w * h);
    const uint8_t *grid = DPTR(GRID_DATA);
    for (int t = 0; t < 128 * 128; t++) {
        if (grid[t * TILE_BYTES + 13] <= 1) continue;
        int32_t sx = 0, sy = 0;
        uint32_t mx = (uint32_t)((t & 127) << 8 | 0x80), my = (uint32_t)((t >> 7) << 8 | 0x80);
        GAME_CALL(0x55630, (uint32_t)(uintptr_t)&sx, (uint32_t)(uintptr_t)&sy, mx, my);
        int cx = sx + left, cy = sy;
        if (cx < -48 || cx >= w + 48 || cy < -24 || cy >= h + 24) continue;
        for (int dy = -20; dy <= 20; dy++) {
            int y = cy + dy;
            if (y < 0 || y >= h) continue;
            int half = 40 - abs(dy) * 2;
            int x0 = cx - half, x1 = cx + half;
            if (x0 < 0) x0 = 0;
            if (x1 > w - 1) x1 = w - 1;
            if (x0 <= x1) memset(goop_mask + (size_t)y * w + x0, 1, (size_t)(x1 - x0 + 1));
        }
    }
}

/* The specks use the same palette entries as the snow (7..36), so on a
 * snow tile that holds GOOP they cannot be told apart: a GOOP-coloured
 * pixel with at least half of its neighbours 6 px away GOOP-coloured too is
 * in a field (snow), not a speck. */
static int goop_field(const uint8_t *row, int x, int y, int w, int h)
{
    static const signed char d[8][2] = {{6, 0}, {-6, 0}, {0, 6}, {0, -6}, {5, 5}, {-5, 5}, {5, -5}, {-5, -5}};
    int n = 0, seen = 0;
    for (int i = 0; i < 8; i++) {
        int sx = x + d[i][0], sy = y + d[i][1];
        if (sx < 0 || sx >= w || sy < 0 || sy >= h) continue;
        seen++;
        n += kind_of[row[(ptrdiff_t)d[i][1] * w + sx]] == FX_GOOP;
    }
    return seen >= 4 && n * 2 >= seen;
}

static inline int goop_tile_at(int x, int y)
{
    x -= fx_shift_x;
    y -= fx_shift_y;
    if (!goop_mask || x < 0 || y < 0 || x >= fw || y >= fh) return 0;
    return goop_mask[(size_t)y * fw + x];
}

/* rows y0..y1-1 of the job; trow is this thread's terrain row */
/* the effects on picture row y, columns xa..xb-1 (all in the map part),
 * into crow (already lut[] of the source) */
static void effects_span(int y, int xa, int xb, uint32_t *crow, const int16_t *trow, const MapRow *mrp, int tq)
{
    int w = job.w, h = job.h, maps = job.maps;
    const unsigned char *src = job.src;
    const uint32_t *lut = job.lut;
    const uint8_t *row = src + (size_t)y * w;
    int wy = base_y + y - fx_shift_y;
    MapRow mr = *mrp;
        for (int x = xa; x < xb; x++) {
            uint8_t k = row[x], kind = kind_of[k];
            int wxp = base_x + x - fx_shift_x;    /* world x (positive) */
            if (!kind) continue;
            if (trow[x] != k) continue;
            int wx = wxp;
            if (kind == FX_WATER) {
                /* sea-coloured specks in the grass (world D's land has
                 * 55..58 texels): inside land, no water effects */
                if (maps && maprow_cell(mr.s0, &mr, wxp) == 0 && SHORE_AT(&mr, wxp) == 0) continue;
                uint8_t ks = k;
                if (fx_layers & L_RIPPLE) {
                    /* ripples: two sine waves, ~1.2 px across and ~0.6 px down */
                    int dxq = (S(wy * 24 + tq * 5) * 13 + S((wx + wy) * 13 - tq * 7 / 2) * 7) / 20;
                    int dyq = S(wx * 19 + tq * 9 / 2);
                    int dx = (dxq * 12 / 10 + (dxq >= 0 ? 2048 : -2048)) / 4096;
                    int dy = (dyq * 6 / 10 + (dyq >= 0 ? 2048 : -2048)) / 4096;
                    if (dx || dy) {
                        int sx = x + dx, sy = y + dy;
                        if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                            uint8_t c = src[(size_t)sy * w + sx];
                            if (kind_of[c] == FX_WATER && (sy == y ? trow[sx] : terrain(sx, sy)) == c) ks = c;   /* never from land or sprites */
                        }
                    }
                }
                uint32_t p = lut[ks];
                if (fx_layers & L_GLINT) {
                    /* glints: the ridge of one domain-warped wave, long wavy
                     * streaks brightening the water's own colour by up to 7% */
                    int warp = S(wy * 9 + tq * 2) / 56 + S(wx * 7 - tq * 3) / 72;
                    int cq = 4096 - abs(S(wx * 11 + wy * 5 + warp + tq * 2));
                    cq = cq * cq / 4096;
                    cq = cq * cq / 4096;
                    p = scale_rgb(p, 4096 + cq * 7 / 100);
                }
                if (maps && (fx_layers & L_FOAM) && maprow_cell(mr.s0, &mr, wxp) < SHORE_FAR + 9) {
                    int sd = SHORE_AT(&mr, wxp);
                    if (sd < SHORE_FAR) p = foam(p, sd, wx, wy, tq);
                }
                crow[x] = p;
            } else {
                if (!(fx_layers & L_GOOP)) continue;
                /* GOOP: a slow soft highlight band with a gentle iridescent tint;
                 * not on the coast's own foam pixels (GOOP-like colours
                 * within 3 px of the sea) */
                int s = S(wx * 9 + wy * 6 + tq);
                if (s <= 0) continue;
                if (maps && maprow_cell(mr.e0, &mr, wxp) <= 6 + 9 && SEA_AT(&mr, wxp) <= 6) continue;
                s = s * s / 4096; s = s * s / 4096; s = s * s / 4096;   /* ^8: narrow */
                if (s < 48) continue;   /* under 1 colour step */
                if (!goop_tile_at(x, y) || goop_field(row, x, y, w, h)) continue;
                int hue = tq * 2 + wx * 5 - wy * 3;
                int ir = 2048 + S(hue) / 2, ig = 2048 + S(hue + 341) / 2, ib = 2048 + S(hue + 683) / 2;
                uint32_t p = lut[k];
                int r = (int)((p >> 16) & 255u) + s * ir / 4096 * 70 / 4096;
                int g = (int)((p >> 8) & 255u) + s * ig / 4096 * 70 / 4096;
                int b = (int)(p & 255u) + s * ib / 4096 * 80 / 4096;
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                crow[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            }
        }
}

static void effects_rows(int y0, int y1, int16_t *trow)
{
    int w = job.w, h = job.h;
    const uint32_t *lut = job.lut;
    for (int y = y0; y < y1; y++) {
        const uint8_t *row = job.src + (size_t)y * w;
        uint32_t *out = (uint32_t *)((uint8_t *)job.dst + (size_t)y * job.dst_pitch);
        uint32_t *crow = job.c_new + (size_t)y * w;
        int x0 = (band && y >= PANEL_ROWS) ? 0 : left;
        for (int x = 0; x < w; x++) crow[x] = lut[row[x]];
        /* pieces of FX_PIECE pixels that are unchanged since the last
         * picture (with the scroll offset) are copied from it; the rest is
         * worked out. A moving unit only costs its own pieces. */
        int sy = y + job.oy, px0 = 0, can = 0, tq = job.tq;
        if (job.reuse && sy >= 0 && sy < h && ((y ^ job.parity) & 1) && job.rt_old[sy] != job.tq) {
            /* this row's turn is next picture: it keeps its step */
            tq = job.rt_old[sy];
        }
        if (job.reuse && sy >= 0 && sy < h && job.rt_old[sy] == tq) {
            px0 = (band && sy >= PANEL_ROWS) ? 0 : left;
            can = 1;
        }
        job.rt_new[y] = tq;
        int lo = x0, hi = w;   /* the copyable window in this row */
        if (can) {
            if (lo < px0 - job.ox) lo = px0 - job.ox;
            if (hi > w - job.ox) hi = w - job.ox;
            if (lo < 0) lo = 0;
            if (hi - lo < 32) can = 0;
        }
        MapRow mr = { 0 };
        int prepared = 0, run = x0;   /* run: start of the span still to work out */
        const uint8_t *orow = can ? job.s_old + (size_t)sy * w + job.ox : NULL;
        const uint32_t *ocrow = can ? job.c_old + (size_t)sy * w + job.ox : NULL;
        for (int xa = can ? lo : w; xa < hi; xa += FX_PIECE) {
            int xb = xa + FX_PIECE < hi ? xa + FX_PIECE : hi;
            if (memcmp(row + xa, orow + xa, (size_t)(xb - xa))) continue;
            if (xa > run) {
                if (!prepared) {
                    int wyp = base_y + y - fx_shift_y;
                    if (job.maps) maprow_set(&mr, wyp);
                    terrain_row(y, trow, w);
                    prepared = 1;
                }
                effects_span(y, run, xa, crow, trow, &mr, tq);
            }
            memcpy(crow + xa, ocrow + xa, (size_t)(xb - xa) * 4);
            run = xb;
        }
        if (run < w) {
            if (!prepared) {
                int wyp = base_y + y - fx_shift_y;
                if (job.maps) maprow_set(&mr, wyp);
                terrain_row(y, trow, w);
            }
            effects_span(y, run, w, crow, trow, &mr, tq);
        }
        memcpy(out, crow, (size_t)w * 4);
        memcpy(job.s_new + (size_t)y * w, row, (size_t)w);
    }
}


static void effects(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut)
{
    uint64_t t0 = SDL_GetPerformanceCounter();
    effects_run(dst, dst_pitch, src, w, h, lut);
    double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    fx_cost_ms += (ms - fx_cost_ms) * 0.05;

    if (ms > fx_max_ms) fx_max_ms = ms;
    if (ms > 8.0) fx_slow_n++;
    fx_n++;
}

/* the longest picture since the last call (the fps log) */
double fx_max_take(void);
double fx_max_take(void) { double m = fx_max_ms; fx_max_ms = 0; return m; }
int fx_slow_take(int *all);
int fx_slow_take(int *all) { int n = fx_slow_n; *all = fx_n; fx_slow_n = fx_n = 0; return n; }


/* The three groups the launcher and the numpad keys switch: water ripples
 * (ripples and glints), shore waves (foam and its noise), GOOP shine.
 * Turning one on also turns the effects on if Numpad 0 had them off. */
void fx_set_enabled(int on);
int fx_enabled(void);
void fx_toggle_group(int g, char *buf, int n);
void fx_toggle_group(int g, char *buf, int n)
{
    static const int masks[3] = { L_RIPPLE | L_GLINT, L_FOAM | L_NOISE, L_GOOP };
    static const char *const names[3] = { "Water ripples", "Shore waves", "GOOP shine" };
    if (g < 0 || g > 2) return;
    int on = (fx_layers & masks[g]) != masks[g] || !fx_enabled();
    if (on) fx_layers |= masks[g];
    else fx_layers &= ~masks[g];
    if (on && !fx_enabled()) fx_set_enabled(1);
    snprintf(buf, (size_t)n, "%s: %s", names[g], on ? "on" : "off");
    gw_log("fx layers %02x", fx_layers);
}

/* debug `fx [on|off|HEX]`: the effects on or off, or the layer mask
 * (1 ripples, 2 glints, 4 foam, 8 its noise, 10 GOOP) */
int fx_debug(const char *arg, char *buf, int n);
int fx_debug(const char *arg, char *buf, int n)
{
    if (arg && !_stricmp(arg, "on")) fx_set_enabled(1);
    else if (arg && !_stricmp(arg, "off")) fx_set_enabled(0);
    else if (arg && *arg) { fx_layers = (int)strtol(arg, NULL, 16) & L_ALL; maps_valid = 0; }
    snprintf(buf, (size_t)n, "fx: %s, layers %02x (1 ripples, 2 glints, 4 foam, 8 noise, 10 GOOP), %.2f ms a picture", fx_enabled() ? "on" : "off", fx_layers, fx_cost_ms);
    return 1;
}

/* for the debug overlay and the layer notice */
double fx_cost(void);
double fx_cost(void) { return lbScreenView.effects ? fx_cost_ms : 0; }



static int fx_on;

int fx_enabled(void);
int fx_enabled(void) { return fx_on; }

void fx_set_enabled(int on);
void fx_set_enabled(int on)
{
    fx_on = on != 0;
    maps_valid = 0;
    lbScreenView.effects = fx_on ? effects : NULL;
}

void fx_install(void);
void fx_install(void)
{
    for (int i = 0; i < 1024; i++) sin_tab[i] = (int16_t)(sin(i * (2.0 * 3.14159265358979323846 / 1024.0)) * 4096.0);
    const char *l = getenv("GWPORT_WATER_LAYERS");
    if (l && *l) fx_layers = (int)strtol(l, NULL, 16) & L_ALL;
    const char *e = getenv("GWPORT_WATER_FX");
    fx_set_enabled(!(e && e[0] == '0'));
}

/* debug `fxdump NAME`: how the effects see the last picture's terrain.
 * NAME.bmp (frame size): land red, the sea's colours blue (the green sea's
 * dark specks taken back as sea: cyan), neither grey, nothing drawn black;
 * pixels in the foam band (shore distance under SHORE_FAR) are lighter,
 * the brighter the nearer the land. The log gets the 48 commonest terrain
 * indices with their colour and class. */
int fx_dump(const char *name, char *msg, int n);
int fx_dump(const char *name, char *msg, int n)
{
    if (!ring || !fw || !fh || !lut_ok) { snprintf(msg, (size_t)n, "fxdump: no level picture yet"); return 0; }
    int sxs = fx_shift_x, sys = fx_shift_y;
    fx_shift_x = fx_shift_y = 0;
    static unsigned cnt[256];
    memset(cnt, 0, sizeof cnt);
    int rowb = (fw * 3 + 3) & ~3;
    uint8_t *img = calloc((size_t)rowb, (size_t)fh);
    if (!img) { fx_shift_x = sxs; fx_shift_y = sys; snprintf(msg, (size_t)n, "fxdump: no memory"); return 0; }
    for (int y = 0; y < fh; y++) {
        uint8_t *o = img + (size_t)(fh - 1 - y) * rowb;
        for (int x = 0; x < fw; x++) {
            int t = terrain(x, y);
            int r = 0, g = 0, b = 0;
            if (t >= 0) {
                cnt[t]++;
                int k = is_land[t] ? 1 : kind_of[t] == FX_WATER ? 2 : 0;
                int back = k == 1 && fx_specks && sea_around(x, y) >= (is_dark[t] ? 8 : 12);
                if (k != 1 && is_ground[t] + (k == 2) && land_around(x, y) >= 12) { r = 120; g = 120; b = 0; }   /* a speck taken as land: olive */
                else if (back) { r = 0; g = 140; b = 160; }
                else if (k == 1) { r = 150; g = 40; b = 30; }
                else if (k == 2) { r = 20; g = 40; b = 150; }
                else { r = g = b = 90; }
                if (wshore && maps_valid) {
                    int sd = wshore[map_index((base_x + x) >> 1, (base_y + y) >> 1)];
                    if (sd < SHORE_FAR) {
                        int f = (SHORE_FAR - sd) * 100 / SHORE_FAR;
                        r += (255 - r) * f / 160; g += (255 - g) * f / 160; b += (255 - b) * f / 160;
                    }
                }
            }
            o[x * 3] = (uint8_t)b; o[x * 3 + 1] = (uint8_t)g; o[x * 3 + 2] = (uint8_t)r;
        }
    }
    fx_shift_x = sxs; fx_shift_y = sys;
    char path[300];
    snprintf(path, sizeof path, "%s.bmp", name);
    FILE *f = fopen(path, "wb");
    if (f) {
        uint32_t sz = (uint32_t)(rowb * fh);
        uint8_t h[54] = { 'B', 'M' };
        uint32_t v;
        v = 54 + sz; memcpy(h + 2, &v, 4);
        v = 54; memcpy(h + 10, &v, 4);
        v = 40; memcpy(h + 14, &v, 4);
        v = (uint32_t)fw; memcpy(h + 18, &v, 4);
        v = (uint32_t)fh; memcpy(h + 22, &v, 4);
        h[26] = 1; h[28] = 24;
        memcpy(h + 34, &sz, 4);
        fwrite(h, 1, 54, f);
        fwrite(img, 1, sz, f);
        fclose(f);
    }
    free(img);
    unsigned total = 0;
    for (int k = 0; k < 256; k++) total += cnt[k];
    gw_log("fxdump: %s, green sea %d, specks %d, %u terrain pixels; commonest indices:", path, fx_green, fx_specks, total);
    for (int i = 0; i < 48; i++) {
        int best = -1;
        for (int k = 0; k < 256; k++) if (cnt[k] && (best < 0 || cnt[k] > cnt[best])) best = k;
        if (best < 0) break;
        uint32_t c = last_lut[best];
        gw_log("fxdump:   %3d  %6u  rgb %3u %3u %3u  %s%s", best, cnt[best], (c >> 16) & 255u, (c >> 8) & 255u, c & 255u,
               is_land[best] ? "land" : kind_of[best] == FX_WATER ? "sea" : "neither", kind_of[best] == FX_GOOP ? " goop" : "");
        cnt[best] = 0;
    }
    snprintf(msg, (size_t)n, "fxdump: %s (%s)", path, f ? "written" : "cannot write");
    return f != NULL;
}
