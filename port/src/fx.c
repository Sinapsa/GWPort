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
 * gives it that hue. The phase is anchored to the world through the view's
 * scroll, so the waves stay put on the sea while the camera moves.
 *
 * Shore waves (GOALS "Visual effects"): along the coast, foam lines roll in
 * towards the land. A distance map (to the nearest land of the terrain
 * picture, counting a row as two columns for the isometric view) is made
 * each picture; water within 12 px of land gets crests that move inwards,
 * broken up along the shore so they come as short wave fronts.
 *
 * GWPORT_WATER_FX=0 starts with it off (the launcher's option); F10 turns it
 * on and off while playing (hotkeys.c). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <SDL3/SDL.h>

#include "er.h"
#include "game.h"

#define CURRENT_IFC 0x157e8
#define PENDING_IFC 0x157ec
#define IFC_LEVEL   0x85e9a
#define B_SCREEN    0x14ca0
#define PANEL_ROWS  480        /* the side panel's height; the strip is below */

/* ER MapDisplay::Draw (EngineRewrite bio/src/mapdisp.cpp) */
extern int32_t map_fx_scroll_x, map_fx_scroll_y, map_fx_left;
extern uint32_t map_fx_frame;
extern uint8_t *map_fx_band;

enum { FX_NONE, FX_WATER, FX_GOOP };
static uint8_t kind_of[256];
static uint8_t is_land[256];      /* for the shore: not sea-like (bluish) and not the black void */
static uint32_t last_lut[256];
static int lut_ok;
static int16_t sin_tab[1024];      /* sin * 4096, 1024 steps per turn */
static int64_t world_x, world_y;   /* world x = screen x + world_x */
static int32_t last_sx, last_sy, last_w, last_h;
static uint32_t last_frame;
static int anchored;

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

static inline uint32_t scale_rgb(uint32_t p, int q)   /* q / 4096 */
{
    int r = (int)((p >> 16) & 255u) * q / 4096, g = (int)((p >> 8) & 255u) * q / 4096, b = (int)(p & 255u) * q / 4096;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

/* distance to land (half pixels, 255 = far), for the shore waves */
static uint8_t *shore, *shore_tmp;
static size_t shore_n;
#define SHORE_FAR 24   /* half pixels: 12 px */
#define MIN(a, b) ((a) < (b) ? (a) : (b))

static void shore_map(int w, int h)
{
    size_t n = (size_t)w * h;
    if (n > shore_n) {
        free(shore);
        free(shore_tmp);
        shore = malloc(n);
        shore_tmp = malloc(n);
        shore_n = shore && shore_tmp ? n : 0;
        if (!shore_n) { free(shore); free(shore_tmp); shore = shore_tmp = NULL; return; }
    }
    /* land: terrain that is not sea. Both have specks of the other's
     * colours (the sea's texture, flowers on land), so a pixel is land when
     * most of the 5 x 3 around it is (counted over the part on screen) */
    for (int y = 0; y < h; y++) {
        uint8_t *l = shore_tmp + (size_t)y * w, *c = shore + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            int t = terrain(x, y);
            l[x] = t >= 0 && is_land[t];
        }
        int sum = 0;   /* land in x-2..x+2 */
        for (int k = 0; k <= 2 && k < w; k++) sum += l[k];
        for (int x = 0; x < w; x++) {
            c[x] = (uint8_t)sum;
            if (x + 3 < w) sum += l[x + 3];
            if (x - 2 >= 0) sum -= l[x - 2];
        }
    }
    for (int y = 0; y < h; y++) {
        const uint8_t *c = shore + (size_t)y * w, *u = y ? c - w : NULL, *b = y + 1 < h ? c + w : NULL;
        uint8_t *l = shore_tmp + (size_t)y * w;
        int rows = 1 + (u != NULL) + (b != NULL);
        for (int x = 0; x < w; x++) {
            int cols = MIN(x + 2, w - 1) - (x < 2 ? 0 : x - 2) + 1;
            int n = c[x] + (u ? u[x] : 0) + (b ? b[x] : 0);
            l[x] = 2 * n > rows * cols;
        }
    }
    for (size_t i = 0; i < n; i++) shore[i] = shore_tmp[i] ? 0 : 255;
    /* chamfer distance: 2 a column, 4 a row (the view is squashed 2:1),
     * 5 a diagonal step; two passes */
    for (int y = 0; y < h; y++) {
        uint8_t *d = shore + (size_t)y * w, *u = y ? d - w : NULL;
        for (int x = 0; x < w; x++) {
            int v = d[x];
            if (!v) continue;
            if (x) v = MIN(v, d[x - 1] + 2);
            if (u) {
                v = MIN(v, u[x] + 4);
                if (x) v = MIN(v, u[x - 1] + 5);
                if (x + 1 < w) v = MIN(v, u[x + 1] + 5);
            }
            d[x] = (uint8_t)MIN(v, 255);
        }
    }
    for (int y = h - 1; y >= 0; y--) {
        uint8_t *d = shore + (size_t)y * w, *b = y + 1 < h ? d + w : NULL;
        for (int x = w - 1; x >= 0; x--) {
            int v = d[x];
            if (!v) continue;
            if (x + 1 < w) v = MIN(v, d[x + 1] + 2);
            if (b) {
                v = MIN(v, b[x] + 4);
                if (x + 1 < w) v = MIN(v, b[x + 1] + 5);
                if (x) v = MIN(v, b[x - 1] + 5);
            }
            d[x] = (uint8_t)MIN(v, 255);
        }
    }
}

/* shore waves on the colour p at sd half pixels from land: crests every
 * 6 px of distance, rolling in (about 1.5 crests a second), fading out to
 * sea, broken up along the coast */
static uint32_t foam(uint32_t p, int sd, int wx, int wy, int tq)
{
    int c = S(sd * 1024 / 12 + tq * 24 + S(wx * 3 + wy * 7) / 24);
    if (c <= 0) return p;
    c = c * c / 4096; c = c * c / 4096;                     /* narrow crests */
    int along = 2048 + S(wx * 4 - wy * 6 + tq * 3) / 2;    /* 0..4096 */
    int fade = (SHORE_FAR - sd) * 4096 / SHORE_FAR;
    int f = c * along / 4096 * fade / 4096;                 /* 0..4096 */
    int r = (int)((p >> 16) & 255u), g = (int)((p >> 8) & 255u), b = (int)(p & 255u);
    r += (230 - r) * f / 4096 * 45 / 100;
    g += (240 - g) * f / 4096 * 45 / 100;
    b += (240 - b) * f / 4096 * 45 / 100;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void effects(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut)
{
    if (D32(CURRENT_IFC) != g_data_base + IFC_LEVEL || D32(PENDING_IFC) || !map_fx_frame) {
        anchored = 0;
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

    classify(lut);
    /* keep the phase on the world: add the view's scroll since the last frame */
    if (anchored && (w != last_w || h != last_h)) anchored = 0;
    if (!anchored) {
        world_x = sx0;
        world_y = sy0;
        anchored = 1;
    } else if (map_fx_frame != last_frame) {
        int rw = w - left;
        int d = sx0 - last_sx, e = sy0 - last_sy;
        if (d > rw / 2) d -= rw; else if (d < -rw / 2) d += rw;
        if (e > h / 2) e -= h; else if (e < -h / 2) e += h;
        world_x += d;
        world_y += e;
    }
    last_sx = sx0; last_sy = sy0; last_w = w; last_h = h; last_frame = map_fx_frame;

    shore_map(w, h);
    uint64_t freq = SDL_GetPerformanceFrequency();
    int tq = (int)((SDL_GetPerformanceCounter() % (freq * 4096u)) * 64u / freq);   /* 64 steps a second */

    for (int y = 0; y < h; y++) {
        const uint8_t *row = src + (size_t)y * w;
        uint32_t *out = (uint32_t *)((uint8_t *)dst + (size_t)y * dst_pitch);
        int wy = (int)(y - fx_shift_y + world_y);
        int x0 = (band && y >= PANEL_ROWS) ? 0 : left;
        for (int x = x0; x < w; x++) {
            uint8_t k = row[x], kind = kind_of[k];
            if (!kind) {
                /* the sea's specks and the wet sand also get the surf */
                int sd = shore ? shore[(size_t)y * w + x] : 255;
                if (sd > 0 && sd < SHORE_FAR && terrain(x, y) == k)
                    out[x] = foam(lut[k], sd, (int)(x - fx_shift_x + world_x), wy, tq);
                continue;
            }
            if (terrain(x, y) != k) continue;
            int wx = (int)(x - fx_shift_x + world_x);
            if (kind == FX_WATER) {
                /* ripples: two sine waves, ~1.2 px across and ~0.6 px down */
                int dxq = (S(wy * 24 + tq * 5) * 13 + S((wx + wy) * 13 - tq * 7 / 2) * 7) / 20;
                int dyq = S(wx * 19 + tq * 9 / 2);
                int dx = (dxq * 12 / 10 + (dxq >= 0 ? 2048 : -2048)) / 4096;
                int dy = (dyq * 6 / 10 + (dyq >= 0 ? 2048 : -2048)) / 4096;
                uint8_t ks = k;
                if (dx || dy) {
                    int sx = x + dx, sy = y + dy;
                    if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                        uint8_t c = src[(size_t)sy * w + sx];
                        if (kind_of[c] == FX_WATER && terrain(sx, sy) == c) ks = c;   /* never from land or sprites */
                    }
                }
                /* glints: the ridge of one domain-warped wave, long wavy streaks
                 * brightening the water's own colour by up to 7% */
                int warp = S(wy * 9 + tq * 2) / 56 + S(wx * 7 - tq * 3) / 72;
                int cq = 4096 - abs(S(wx * 11 + wy * 5 + warp + tq * 2));
                cq = cq * cq / 4096;
                cq = cq * cq / 4096;
                uint32_t p = scale_rgb(lut[ks], 4096 + cq * 7 / 100);
                int sd = shore ? shore[(size_t)y * w + x] : 255;
                out[x] = sd < SHORE_FAR ? foam(p, sd, wx, wy, tq) : p;
            } else {
                /* GOOP: a slow soft highlight band with a gentle iridescent tint */
                int s = S(wx * 9 + wy * 6 + tq);
                if (s <= 0) continue;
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

static int fx_on;

int fx_enabled(void);
int fx_enabled(void) { return fx_on; }

void fx_set_enabled(int on);
void fx_set_enabled(int on)
{
    fx_on = on != 0;
    anchored = 0;
    lbScreenView.effects = fx_on ? effects : NULL;
}

void fx_install(void);
void fx_install(void)
{
    for (int i = 0; i < 1024; i++) sin_tab[i] = (int16_t)(sin(i * (2.0 * 3.14159265358979323846 / 1024.0)) * 4096.0);
    const char *e = getenv("GWPORT_WATER_FX");
    fx_set_enabled(!(e && e[0] == '0'));
}
