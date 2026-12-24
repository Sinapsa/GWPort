/* Keys for the port (not the game's), the short notices they show, and the
 * debug overlay.
 *
 * Keys (taken through lbKeyHook before the game sees them), all Ctrl +
 * numpad, clear of the game's keys and of the SALMONAXE cheat keys (letters
 * and F5..F10; GOALS "Keys clear of the cheat keys"). Since v0.9.78 Ctrl
 * must be held (the user: typing numbers on the numpad switched the
 * effects); without it the game gets the key. The turbo ends when Numpad 5
 * is let go, with or without Ctrl. Below "Numpad N" means Ctrl + Numpad N:
 * By kind, a row each (v0.9.3; GOALS "group the numpad keys by kind"):
 *   picture (top row)
 *   Numpad 7      screen filter: Sharp / CRT Pro / CRT Guest with the GPU
 *                 renderer, Sharp / CRT (on the CPU) without it
 *                 (lbScreenFilter, ER sscreen.cpp; filter_shown, er.h)
 *   Numpad 8      NTSC colour: off / simple / Guest (GPU only)
 *   Numpad 9      EPX on / off (lbScreenEpx; since v0.9.56 apart from the
 *                 filter, so it stays on under CRT and CRT Pro)
 *   speed (middle row, and + / - beside it)
 *   Numpad 4      game speed: Slow 30 / Normal 45 / Fast 60 turns per second
 *                 (the frame cap, lbFrameRateLimit: one turn per frame)
 *   Numpad 5      turbo while held: 4 x the game speed (up to 240 turns a
 *                 second; pictures still at most at the display's rate)
 *   Numpad + / -  scroll speed in a level: Slow / Medium / Fast (ER
 *                 MapDisplay::ScrollHandler, map_scroll_speed)
 *   effects (bottom row)
 *   Numpad 0      water and GOOP effects on / off (fx.c)
 *   Numpad 1/2/3  water ripples / shore waves / GOOP shine on / off
 *                 (fx.c fx_toggle_group; also the launcher's three options)
 *   apart
 *   Numpad /      the v1.1 cheat mode (SALMONAXE) off: v1.1 has no way back
 *                 (0x54cb0 stops reading keys once it is on, and typing it
 *                 again would run the cheat keys). Also ends --debug's.
 *   W A S D       scroll the map in a level, like the arrow keys (launcher
 *                 option, on by default; GWPORT_WASD=0 off). They hold the
 *                 extended arrows in lbKeyOn, which the scroller, ER
 *                 MapDisplay::ScrollHandler, polls (after GWRecomp). The game
 *                 always gets the letters too; with the cheat mode on they do
 *                 not scroll (they are cheat keys then).
 * Until v0.8.62 these were F10, F7, F9, F8 and + / -, with Ctrl+F1..F5 for
 * the five water layers; until v0.9.2 Numpad 4 was the filter, 5 the game
 * speed, 6 the turbo and 7 the cheat mode off.
 * F2 is the game's own (0x6185b).
 * Changes last for the session; the launcher keeps the saved settings.
 *
 * The overlay is the text at the top right (lbScreenView.overlay): a notice
 * for 2.5 s after a key, else, while the v1.1 cheat mode is on (typing
 * SALMONAXE on the mission screen sets runFlags bit 0x10 at data 0x17661,
 * 0x54cb0), the frame rate, the game speed and the map zoom.
 * --debug (GWPORT_DEBUG=1) keeps that bit set from the start. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "er.h"
#include "game.h"
#include "trap.h"

#define SCROLL_GATE   0x85e1d   /* bit 0: no map scrolling (also while dragging a box) */
#define LB_KEY_ON     0x9caf0   /* lbKeyOn[256], extended keys at 0x80 + scancode */
#define RUN_FLAGS_1   0x17661   /* runFlags, second byte */
#define CHEAT_BIT     0x10      /* set by SALMONAXE */
#define CHEAT_TYPED   0x7fadc   /* the typed letters 0x54cb0 compares with "EXANOMLAS" */
#define TURN_COUNTER  0x17472
#define CURRENT_IFC   0x157e8
#define PENDING_IFC   0x157ec
#define IFC_LEVEL     0x85e9a

extern int32_t map_edge_scroll;    /* ER mapdisp.cpp: 0 = no pointer edge scroll */
extern int32_t map_scroll_speed;   /* ER mapdisp.cpp: 0 slow, 1 medium, 2 fast */
int fx_enabled(void);
void fx_set_enabled(int on);
int zoom_info(char *buf, int n);
void fx_toggle_group(int g, char *buf, int n);
double fx_cost(void);

static const unsigned speeds[3] = { 30, 45, 60 };
static const char *const speed_names[3] = { "Slow", "Normal", "Fast" };
static const char *const scroll_names[3] = { "slow", "medium", "fast" };

static char notice[80];
static uint64_t notice_until;
static int debug_mode = -1;

static void show_notice(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(notice, sizeof notice, fmt, ap);
    va_end(ap);
    notice_until = SDL_GetTicks() + 2500;
    gw_log("hotkey: %s", notice);
}

static int in_level(void)
{
    return D32(CURRENT_IFC) == g_data_base + IFC_LEVEL && !D32(PENDING_IFC);
}

/* WASD scrolling (launcher option, on by default, GWPORT_WASD=0 turns it
 * off). While the cheat mode is on it does nothing: W, S (level select)
 * and the other letters are the cheat keys then. The building shortcuts
 * keep clear of W A S D. Held directions (bit 0 up, 1 down, 2 left,
 * 3 right) and the lbKeyOn entries they hold. */
static int wasd_on;
static unsigned pan_held, pan_set;
static const unsigned pan_key[4] = { 0xc8, 0xd0, 0xcb, 0xcd };
static const SDL_Scancode pan_arrow[4] = { SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT };

static int pan_bit(int sc)
{
    switch (sc) {
    case SDL_SCANCODE_W: return 1;
    case SDL_SCANCODE_S: return 2;
    case SDL_SCANCODE_A: return 4;
    case SDL_SCANCODE_D: return 8;
    }
    return 0;
}

/* every poll: the held directions into lbKeyOn while the map scrolls */
static void pan_update(void)
{
    unsigned want = in_level() && !(D8(SCROLL_GATE) & 1) && !(D8(RUN_FLAGS_1) & CHEAT_BIT) ? pan_held : 0;
    const bool *ks = SDL_GetKeyboardState(NULL);
    for (int i = 0; i < 4; i++) {
        unsigned b = 1u << i;
        if (want & b)
            D8(LB_KEY_ON + pan_key[i]) = 1;
        else if ((pan_set & b) && !(ks && ks[pan_arrow[i]]))
            D8(LB_KEY_ON + pan_key[i]) = 0;   /* unless the real arrow is held */
    }
    pan_set = want;
}

static unsigned turbo_base;   /* the speed under the turbo; 0 = no turbo */
static uint8_t turbo_target;  /* the game's own target speed under the turbo */
#define GAME_TARGET_TPS 0x174a3   /* the game loop's throttle (0x827b6) aims at it */

int buildkeys_key(int sc, int down);
int net_speed_locked(void);
int net_paste(int act);   /* net.c */
int net_frame(void);
void buildkeys_poll(void);
int hotkeys_as_ctrl;   /* 1: as if Ctrl were held (the debug command hotkey, debugcmd.c) */
static unsigned char key_hook(int sc, unsigned char down, unsigned char repeat)
{
    SDL_Keymod mod = SDL_GetModState();
    if (((sc == SDL_SCANCODE_V && (mod & SDL_KMOD_CTRL)) || (sc == SDL_SCANCODE_INSERT && (mod & SDL_KMOD_SHIFT))) &&
        net_paste(down && !repeat))
        return 1;   /* paste into the Multiplay screen's fields (net.c) */
    if (!repeat && buildkeys_key(sc, down)) return 1;   /* building shortcuts (buildkeys.c) */
    int pb = wasd_on ? pan_bit(sc) : 0;
    if (pb && !(SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
        if (down) pan_held |= (unsigned)pb;
        else pan_held &= ~(unsigned)pb;
        if (down) pan_update();
        return 0;   /* the game still gets the letter (SALMONAXE, the cheat keys) */
    }
    if (pb && !down) pan_held &= ~(unsigned)pb;
    switch (sc) {   /* the port's numpad keys need Ctrl (v0.9.78) */
    case SDL_SCANCODE_KP_0: case SDL_SCANCODE_KP_1: case SDL_SCANCODE_KP_2: case SDL_SCANCODE_KP_3:
    case SDL_SCANCODE_KP_4: case SDL_SCANCODE_KP_5: case SDL_SCANCODE_KP_7: case SDL_SCANCODE_KP_8:
    case SDL_SCANCODE_KP_9: case SDL_SCANCODE_KP_DIVIDE: case SDL_SCANCODE_KP_PLUS: case SDL_SCANCODE_KP_MINUS:
        if (!(mod & SDL_KMOD_CTRL) && !hotkeys_as_ctrl && !(sc == SDL_SCANCODE_KP_5 && !down && turbo_base))
            return 0;
        break;
    default: break;
    }
    switch (sc) {
    case SDL_SCANCODE_KP_5:   /* turbo while held */
    case SDL_SCANCODE_KP_4:   /* game speed */
        if (net_speed_locked()) {   /* a network game: the host's speed (net.c) */
            if (down && !repeat) show_notice("Game speed: set by the host");
            return 1;
        }
        break;
    default: break;
    }
    switch (sc) {
    case SDL_SCANCODE_KP_5:   /* turbo while held */
        if (down && !turbo_base) {
            turbo_base = lbFrameRateLimit ? lbFrameRateLimit : 60;
            lbFrameRateLimit = turbo_base * 4;
            /* the game's throttle would hold it at its target (63): while
             * the key is held it aims at 250 */
            turbo_target = D8(GAME_TARGET_TPS);
            D8(GAME_TARGET_TPS) = 250;
            show_notice("Turbo: %u turns a second", lbFrameRateLimit);
        } else if (!down && turbo_base) {
            lbFrameRateLimit = turbo_base;
            turbo_base = 0;
            D8(GAME_TARGET_TPS) = turbo_target;
            notice_until = 0;
        }
        return 1;
    case SDL_SCANCODE_KP_4:   /* game speed */
        if (down && !repeat) {
            unsigned cur = turbo_base ? turbo_base : lbFrameRateLimit;
            int i = 0;
            while (i < 3 && speeds[i] <= cur) i++;   /* the next faster one */
            if (i == 3) i = 0;
            if (turbo_base) {
                turbo_base = speeds[i];
                lbFrameRateLimit = speeds[i] * 4;
            } else
                lbFrameRateLimit = speeds[i];
            show_notice("Game speed: %s %u", speed_names[i], speeds[i]);
        }
        return 1;
    case SDL_SCANCODE_KP_7:   /* the scaling filter */
        if (down && !repeat) {
            if (lbScreenFilter == 1) { lbScreenFilter = 0; lbScreenEpx = 1; }   /* the old Sharp + EPX */
            int sh = LbScreenShaders(), f = filter_shown(lbScreenFilter, sh);
            /* GPU: Sharp, CRT Pro, CRT Guest; no GPU: Sharp, CRT (CPU) */
            lbScreenFilter = sh ? (f == 0 ? 3 : f == 3 ? 4 : 0) : (f == 0 ? 2 : 0);
            show_notice("Filter: %s%s", filter_name(lbScreenFilter),
                        lbScreenEpx && lbScreenFilter < 4 ? " + EPX" : "");
        }
        return 1;
    case SDL_SCANCODE_KP_8:   /* the NTSC stage: off, simple, Guest (GPU renderer only) */
        if (down && !repeat) {
            if (LbScreenShaders()) {
                lbScreenNtsc = (lbScreenNtsc + 1) % LB_SCREEN_NTSC;
                show_notice("NTSC: %s", ntsc_name(lbScreenNtsc));
            } else
                show_notice("NTSC needs Direct3D 12");
        }
        return 1;
    case SDL_SCANCODE_KP_9:   /* EPX on its own */
        if (down && !repeat) {
            if (lbScreenFilter == 1) { lbScreenFilter = 0; lbScreenEpx = 1; }
            lbScreenEpx = !lbScreenEpx;
            show_notice("EPX: %s", lbScreenEpx ? "on" : "off");
        }
        return 1;
    case SDL_SCANCODE_KP_1: case SDL_SCANCODE_KP_2: case SDL_SCANCODE_KP_3:
        if (down && !repeat) {
            char b[72];
            fx_toggle_group(sc - SDL_SCANCODE_KP_1, b, sizeof b);
            show_notice("%s", b);
        }
        return 1;
    case SDL_SCANCODE_KP_DIVIDE:   /* the cheat mode off */
        if (down) {
            int was = D8(RUN_FLAGS_1) & CHEAT_BIT;
            D8(RUN_FLAGS_1) &= (uint8_t)~CHEAT_BIT;
            /* the typed letters (data 0x7fadc, the last 9, newest first)
             * still spell it: 0x54cb0, every turn, would set it again at
             * the next key (Ctrl) */
            memset(DPTR(CHEAT_TYPED), 0, 9);
            debug_mode = 0;
            show_notice(was ? "Cheat mode off" : "Cheat mode is not on");
        }
        return 1;
    case SDL_SCANCODE_KP_0:
        if (down && !repeat) {
            fx_set_enabled(!fx_enabled());
            show_notice("Water and GOOP: %s", fx_enabled() ? "on" : "off");
        }
        return 1;
    case SDL_SCANCODE_KP_PLUS: case SDL_SCANCODE_KP_MINUS: {
        if (!in_level()) return 0;
        if (down) {
            int up = sc == SDL_SCANCODE_KP_PLUS;
            int s = map_scroll_speed + (up ? 1 : -1);
            if (s < 0) s = 0;
            if (s > 2) s = 2;
            map_scroll_speed = s;
            show_notice("Scroll speed: %s", scroll_names[s]);
        }
        return 1;
    }
    }
    return 0;
}

/* LbInputPoll: --debug keeps the cheat mode on (the game clears runFlags
 * at start, so it is set again on every poll) */
void hotkeys_poll(void);
void hotkeys_poll(void)
{
    if (debug_mode < 0) {
        const char *e = getenv("GWPORT_DEBUG");
        debug_mode = e && e[0] && e[0] != '0';
        if (debug_mode) gw_log("debug mode: the cheat mode (SALMONAXE) is on from the start");
    }
    if (debug_mode) D8(RUN_FLAGS_1) |= CHEAT_BIT;
    if (wasd_on) pan_update();
    buildkeys_poll();
    void specinfo_poll(void);
    specinfo_poll();
    int techlevel_poll(void);
    int t = techlevel_poll();
    if (t > 0) show_notice("Tech level %d", t);
}

/* before every present: the overlay text */
void hotkeys_overlay(void);
void hotkeys_overlay(void)
{
    if (net_frame()) return;   /* a network game (net.c); 1 = its waiting screen, keep that text */
    static char text[224];
    static uint64_t t0;
    static unsigned presents, fps, tps;
    static uint32_t turn0;
    uint64_t now = SDL_GetTicks();
    uint32_t turn = D32(TURN_COUNTER);
    presents++;
    if (!t0) { t0 = now; turn0 = turn; }
    if (now - t0 >= 1000) {
        fps = (unsigned)(presents * 1000 / (now - t0));
        tps = (unsigned)((uint32_t)(turn - turn0) * 1000 / (now - t0));
        if (tps > 1000) tps = 0;   /* the counter was reset (new level, load) */
        presents = 0;
        t0 = now;
        turn0 = turn;
    }
    if (now < notice_until) {
        lbScreenView.overlay = notice;
        return;
    }
    if (!(D8(RUN_FLAGS_1) & CHEAT_BIT)) {
        lbScreenView.overlay = NULL;
        return;
    }
    int n = snprintf(text, sizeof text, "%u fps  %u/%u tps  scroll %s", fps, tps, lbFrameRateLimit,
                     scroll_names[map_scroll_speed < 0 || map_scroll_speed > 2 ? 2 : map_scroll_speed]);
    char z[64];
    if (zoom_info(z, sizeof z) && n > 0 && n < (int)sizeof text)
        n += snprintf(text + n, sizeof text - (size_t)n, "  %s", z);
    if (fx_cost() > 0 && n > 0 && n < (int)sizeof text)
        snprintf(text + n, sizeof text - (size_t)n, "  fx %.1f ms", fx_cost());
    lbScreenView.overlay = text;
}

void hotkeys_install(void);
void hotkeys_install(void)
{
    lbKeyHook = key_hook;
    const char *w = getenv("GWPORT_WASD");
    wasd_on = !(w && w[0] == '0');   /* on unless the launcher turned it off */
    const char *v = getenv("GWPORT_VSYNC");   /* 0 = off; read before the window is made */
    if (v && v[0] == '0') lbScreenVSync = 0;
    const char *e = getenv("GWPORT_SCROLL_SPEED");   /* the launcher's setting */
    if (e && *e >= '0' && *e <= '2') map_scroll_speed = *e - '0';
    e = getenv("GWPORT_EDGE_SCROLL");   /* 0: the pointer on an edge does not scroll */
    if (e && *e == '0') map_edge_scroll = 0;
    e = getenv("GWPORT_FILTER");   /* sharp | epx | crt | crtpro | ntsc */
    for (int i = 0; e && i < LB_SCREEN_FILTERS; i++)
        if (!_stricmp(e, filter_key(i))) lbScreenFilter = i;
    if (lbScreenFilter == 1) { lbScreenFilter = 0; lbScreenEpx = 1; }   /* filter=epx: Sharp + EPX */
    e = getenv("GWPORT_EPX");   /* 1 = EPX on */
    if (e && *e) lbScreenEpx = *e == '1';
    e = getenv("GWPORT_NTSC");   /* off | simple | guest */
    for (int i = 0; e && i < LB_SCREEN_NTSC; i++)
        if (!_stricmp(e, ntsc_key(i))) lbScreenNtsc = i;
}
