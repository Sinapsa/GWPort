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
 * Layers (fx_layers, each can be switched off: Ctrl+F1..F6 while playing,
 * GWPORT_WATER_LAYERS = a hex mask): ripples, glints, foam crests on the
 * water, surf on the sand and specks by the sea, the foam's noise texture,
 * GOOP shine.
 *
 * GWPORT_WATER_FX=0 starts with it off (the launcher's option); F10 turns it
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
static int lut_ok;
static int16_t sin_tab[1024];      /* sin * 4096, 1024 steps per turn */

enum { L_RIPPLE = 1, L_GLINT = 2, L_FOAM = 4, L_SURF = 8, L_NOISE = 16, L_GOOP = 32, L_ALL = 63 };
static int fx_layers = L_ALL;
static double fx_cost_ms;   /* smoothed time per picture */

#define S(p) ((int)sin_tab[(unsigned)(p) & 1023u])

static void classify(const uint32_t *lut)
{
    if (lut_ok && !memcmp(last_lut, lut, sizeof last_lut)) return;
    memcpy(last_lut, lut, sizeof last_lut);
    lut_ok = 1;
    for (int k = 0; k < 256; k++) {
        int r = (lut[k] >> 16) & 255, g = (lut[k] >> 8) & 255, b = lut[k] & 255;
        uint8_t t = FX_NONE;
        if (k >= 51 && k <= 70 && b >= r && g >= r && g + b > 2 * r) t = FX_WATER;   /* teal sea */
        else if (k >= 7 && k <= 44 && b > r && b + 8 >= g) t = FX_GOOP;            /* blue-violet GOOP */
        kind_of[k] = t;
        /* sea-like: the teal sea and the navy fade into the void past the
         * map's edge; grey rock (r = b) and GOOP stay land */
        is_land[k] = t != FX_WATER && r + g + b >= 24 && (t == FX_GOOP || b <= r + 8);
    }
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
#define TILE_BUDGET 96
#define SHORE_FAR 24   /* half pixels: 12 px */
#define MIN(a, b) ((a) < (b) ? (a) : (b))
static uint8_t *wcls, *wshore, *wsea;
static uint8_t tile_dirty[TILES_X * TILES_Y];
static uint16_t dirty_list[TILES_X * TILES_Y];
static int dirty_n;
static int16_t *trow;
static size_t trow_n;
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

static void mark_dirty(int X, int Y)
{
    int row, xo;
    map_row(Y, &row, &xo);
    int tx = ((X + xo) & (WM_W - 1)) / TILE, ty = row / TILE;
    int t = ty * TILES_X + tx;
    if (!tile_dirty[t]) {
        tile_dirty[t] = 1;
        dirty_list[dirty_n++] = (uint16_t)t;
    }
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
    dirty_n = 0;
}

/* recompute the distances of one tile */
static void tile_update(int t)
{
    enum { R = TILE + 2 * MARGIN };
    static uint8_t cls[R * R], land[R * R], sea[R * R];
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
static void maps_update(int w, int h)
{
    if (!maps_alloc()) return;
    int key[3] = { w, h, left };
    if (!maps_valid || memcmp(key, maps_key, sizeof key)) {
        memcpy(maps_key, key, sizeof key);
        maps_clear();
        maps_valid = 1;
        classified_frame = map_fx_frame - 1;
    }
    if (classified_frame != map_fx_frame) {
        classified_frame = map_fx_frame;
        int sxs = fx_shift_x, sys = fx_shift_y;
        fx_shift_x = fx_shift_y = 0;   /* the frame itself */
        for (int y = (base_y & 1); y < h; y += 2) {
            terrain_row(y, trow, w);
            int Y = (base_y + y) >> 1, row, xo;
            map_row(Y, &row, &xo);
            uint8_t *c = wcls + (size_t)row * WM_W;
            int x0 = (base_x & 1);
            for (int x = x0; x < w; x += 2) {
                int tv = trow[x];
                uint8_t k = tv < 0 ? 0 : is_land[tv] ? 1 : kind_of[tv] == FX_WATER ? 2 : 0;
                if (tv < 0) continue;   /* nothing drawn there: keep what was seen */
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
        fx_shift_x = sxs;
        fx_shift_y = sys;
    }
    /* the oldest dirty tiles first */
    int n = dirty_n < TILE_BUDGET ? dirty_n : TILE_BUDGET;
    for (int i = 0; i < n; i++) {
        tile_update(dirty_list[i]);
        tile_dirty[dirty_list[i]] = 0;
    }
    memmove(dirty_list, dirty_list + n, (size_t)(dirty_n - n) * sizeof *dirty_list);
    dirty_n -= n;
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

/* The pixel loop runs on several threads, a band of rows at a time: the
 * smooth option shows up to 120 pictures a second and each gets the
 * effects. Everything the loop reads is set before and not changed while
 * it runs. */
static struct {
    uint32_t *dst; int dst_pitch; const unsigned char *src; int w, h; const uint32_t *lut;
    int maps, tq;
} job;
static void effects_rows(int y0, int y1, int16_t *trow);
#define BAND 16
#define MAX_WORKERS 15
static int n_workers;
static SDL_Semaphore *go_sem, *done_sem;
static SDL_AtomicInt next_band;
static int16_t *worker_row[MAX_WORKERS + 1];
static int worker_row_n;

static void take_bands(int16_t *trow)
{
    for (;;) {
        int b = SDL_AddAtomicInt(&next_band, 1);
        int y0 = b * BAND;
        if (y0 >= job.h) break;
        effects_rows(y0, y0 + BAND < job.h ? y0 + BAND : job.h, trow);
    }
}

static int SDLCALL worker(void *arg)
{
    int i = (int)(intptr_t)arg;
    for (;;) {
        SDL_WaitSemaphore(go_sem);
        take_bands(worker_row[i]);
        SDL_SignalSemaphore(done_sem);
    }
    return 0;
}

static void pool_start(void)
{
    static int tried;
    if (tried) return;
    tried = 1;
    const char *e = getenv("GWPORT_FX_THREADS");   /* the total, 1 = no helpers */
    int n = e && *e ? atoi(e) : SDL_GetNumLogicalCPUCores();
    if (n > MAX_WORKERS + 1) n = MAX_WORKERS + 1;
    if (n < 1) n = 1;
    go_sem = SDL_CreateSemaphore(0);
    done_sem = SDL_CreateSemaphore(0);
    if (!go_sem || !done_sem) return;
    for (int i = 1; i < n; i++) {
        if (!SDL_CreateThread(worker, "fx", (void *)(intptr_t)i)) break;
        n_workers++;
    }
    gw_log("fx: %d threads", n_workers + 1);
}

static void run_rows(void)
{
    pool_start();
    if ((size_t)job.w > (size_t)worker_row_n) {
        for (int i = 0; i <= MAX_WORKERS; i++) {
            free(worker_row[i]);
            worker_row[i] = malloc((size_t)job.w * sizeof(int16_t));
            if (!worker_row[i]) { worker_row_n = 0; return; }
        }
        worker_row_n = job.w;
    }
    SDL_SetAtomicInt(&next_band, 0);
    for (int i = 0; i < n_workers; i++) SDL_SignalSemaphore(go_sem);
    take_bands(worker_row[0]);
    for (int i = 0; i < n_workers; i++) SDL_WaitSemaphore(done_sem);
}

static void effects_run(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut)
{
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

    if ((size_t)w > trow_n) {
        free(trow);
        trow = malloc((size_t)w * sizeof *trow);
        trow_n = trow ? (size_t)w : 0;
        if (!trow) return;
    }
    if (!fx_layers) return;
    classify(lut);
    /* world position of frame pixel (0, 0), kept positive (multiples of the
     * (8192, 0) and (0, 4096) periods added) */
    base_x = 32 * (map_fx_win_x - map_fx_win_y) + 8192 * 4;
    base_y = 16 * (map_fx_win_x + map_fx_win_y) + 4096 * 4;

    int need_maps = fx_layers & (L_FOAM | L_SURF | L_GOOP);
    if (need_maps) maps_update(w, h);
    uint64_t freq = SDL_GetPerformanceFrequency();
    job.dst = dst; job.dst_pitch = dst_pitch; job.src = src; job.w = w; job.h = h; job.lut = lut;
    job.maps = need_maps && wcls != NULL;
    job.tq = (int)((SDL_GetPerformanceCounter() % (freq * 4096u)) * 64u / freq);   /* 64 steps a second */
    run_rows();
}


/* rows y0..y1-1 of the job; trow is this thread's terrain row */
static void effects_rows(int y0, int y1, int16_t *trow)
{
    uint32_t *dst = job.dst;
    int dst_pitch = job.dst_pitch, w = job.w, h = job.h, maps = job.maps, tq = job.tq;
    const unsigned char *src = job.src;
    const uint32_t *lut = job.lut;
    for (int y = y0; y < y1; y++) {
        const uint8_t *row = src + (size_t)y * w;
        uint32_t *out = (uint32_t *)((uint8_t *)dst + (size_t)y * dst_pitch);
        int wyp = base_y + y - fx_shift_y;        /* world y (positive) */
        int wy = wyp;
        MapRow mr;
        if (maps) maprow_set(&mr, wyp);
        terrain_row(y, trow, w);
        int x0 = (band && y >= PANEL_ROWS) ? 0 : left;
        for (int x = x0; x < w; x++) {
            uint8_t k = row[x], kind = kind_of[k];
            int wxp = base_x + x - fx_shift_x;    /* world x (positive) */
            if (!kind) {
                /* the sea's specks and the wet sand also get the surf */
                if (!(maps && (fx_layers & L_SURF))) continue;
                /* cells next to each other differ by at most 9 */
                if (maprow_cell(mr.e0, &mr, wxp) > 4 + 9 || maprow_cell(mr.s0, &mr, wxp) >= SHORE_FAR + 9) continue;
                if (SEA_AT(&mr, wxp) > 4) continue;
                int sd = SHORE_AT(&mr, wxp);
                if (sd > 0 && sd < SHORE_FAR && trow[x] == k)
                    out[x] = foam(lut[k], sd, wxp, wy, tq);
                continue;
            }
            if (trow[x] != k) continue;
            int wx = wxp;
            if (kind == FX_WATER) {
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
                out[x] = p;
            } else {
                if (!(fx_layers & L_GOOP)) continue;
                /* GOOP: a slow soft highlight band with a gentle iridescent tint;
                 * not on the coast's own foam pixels (GOOP-like colours
                 * within 3 px of the sea) */
                int s = S(wx * 9 + wy * 6 + tq);
                if (s <= 0) continue;
                if (maps && maprow_cell(mr.e0, &mr, wxp) <= 6 + 9 && SEA_AT(&mr, wxp) <= 6) continue;
                s = s * s / 4096; s = s * s / 4096; s = s * s / 4096;   /* ^8: narrow */
                int hue = tq * 2 + wx * 5 - wy * 3;
                int ir = 2048 + S(hue) / 2, ig = 2048 + S(hue + 341) / 2, ib = 2048 + S(hue + 683) / 2;
                uint32_t p = lut[k];
                int r = (int)((p >> 16) & 255u) + s * ir / 4096 * 70 / 4096;
                int g = (int)((p >> 8) & 255u) + s * ig / 4096 * 70 / 4096;
                int b = (int)(p & 255u) + s * ib / 4096 * 80 / 4096;
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                out[x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
            }
        }
    }
}


static void effects(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut)
{
    uint64_t t0 = SDL_GetPerformanceCounter();
    effects_run(dst, dst_pitch, src, w, h, lut);
    double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    fx_cost_ms += (ms - fx_cost_ms) * 0.05;
}

/* for the debug overlay and the layer notice */
double fx_cost(void);
double fx_cost(void) { return lbScreenView.effects ? fx_cost_ms : 0; }

static const char *const layer_names[6] = { "Ripples", "Glints", "Foam", "Surf", "Foam noise", "GOOP shine" };

/* Ctrl+F1..F6: switch layer i (0..5); writes the notice text */
void fx_toggle_layer(int i, char *buf, int n);
void fx_toggle_layer(int i, char *buf, int n)
{
    if (i < 0 || i > 5) return;
    fx_layers ^= 1 << i;
    char st[7];
    for (int k = 0; k < 6; k++) st[k] = fx_layers & (1 << k) ? "RGFSNP"[k] : '-';
    st[6] = 0;
    snprintf(buf, (size_t)n, "%s: %s  [%s]", layer_names[i], fx_layers & (1 << i) ? "on" : "off", st);
    gw_log("fx layers %02x", fx_layers);
}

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
