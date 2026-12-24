/* Input glue: EngineRewrite's window events (LbInput*, bfwindows.h) are fed
 * to the game's own DOS-level input code, which is not rewritten yet:
 *   - keys become IRQ1 interrupts for the game's int 9 handler, which reads
 *     the scancode from port 0x60, and go into a BIOS buffer for int 16h;
 *   - the mouse is an emulated int 33h driver that calls the event handler
 *     the game registered (function 0Ch) with mickey deltas.
 * When the keyboard/mouse modules are rewritten in EngineRewrite, this file
 * shrinks to nothing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "er.h"
#include "game.h"
#include "hook.h"
#include "trap.h"

/* mouse library state (smouse.cpp, GW.EXE v1.1) */
#define MOUSE_RATIO_X       0x9de4c
#define MOUSE_RATIO_Y       0x9de50
#define MOUSE_PREV_MICKEY_X 0x9ee64 /* s16, the SI of the previous event */
#define MOUSE_PREV_MICKEY_Y 0x9ee66
#define MOUSE_PENDING_X     0x9ee68
#define MOUSE_PENDING_Y     0x9ee6c
#define MOUSE_PENDING       0x9ee70

/* ------------------------------------------------------------- keyboard */

static uint8_t port60;

int input_port_in(uint16_t port, uint32_t *value)
{
    if (port == 0x60) { *value = port60; return 1; }
    if (port == 0x61 || port == 0x64) { *value = 0; return 1; }
    return 0;
}

static void kb_byte(uint8_t b)
{
    uint32_t h = dos_get_vector(0x09);
    port60 = b;
    if (h) irq_invoke((void *)(uintptr_t)h);
}

static void kb_code(unsigned code, int down)
{
    if (code & 0x100) kb_byte(0xE0);
    kb_byte((uint8_t)(code | (down ? 0 : 0x80)));
}

/* A key released in the same pump it was pressed in would never be seen by
 * a game polling lbKeyOn once per frame, so such releases wait one pump. */
static unsigned pressed_now[16], deferred[16];
static int npressed_now, ndeferred;

static void kb_press_release(unsigned code, int down)
{
    if (down) {
        if (npressed_now < 16) pressed_now[npressed_now++] = code;
        kb_code(code, 1);
        return;
    }
    for (int i = 0; i < npressed_now; i++)
        if (pressed_now[i] == code) {
            if (ndeferred < 16) deferred[ndeferred++] = code;
            return;
        }
    kb_code(code, 0);
}

/* BIOS keyboard buffer (int 16h): scancode << 8 | ASCII */
static uint16_t bios_keys[32];
static int bios_head, bios_tail;

static void bios_key_push(unsigned code, unsigned char ascii)
{
    int next = (bios_tail + 1) % 32;
    if (next == bios_head) return;
    bios_keys[bios_tail] = (uint16_t)((code & 0xFF) << 8 | ascii);
    bios_tail = next;
}

int keyboard_int16(CONTEXT *c)
{
    switch (AH(c)) {
    case 0x00: case 0x10:   /* read key (not blocking here: 0 if empty) */
        if (bios_head != bios_tail) {
            set_ax(c, bios_keys[bios_head]);
            bios_head = (bios_head + 1) % 32;
        } else {
            set_ax(c, 0);
        }
        return 1;
    case 0x01: case 0x11:   /* key available? ZF=1 if not */
        if (bios_head != bios_tail) {
            set_ax(c, bios_keys[bios_head]);
            c->EFlags &= ~ZF_FLAG;
        } else {
            c->EFlags |= ZF_FLAG;
        }
        return 1;
    case 0x02: case 0x12: { /* shift flags */
        SDL_Keymod m = SDL_GetModState();
        uint16_t f = 0;
        if (m & SDL_KMOD_RSHIFT) f |= 0x01;
        if (m & SDL_KMOD_LSHIFT) f |= 0x02;
        if (m & SDL_KMOD_CTRL) f |= 0x04;
        if (m & SDL_KMOD_ALT) f |= 0x08;
        if (m & SDL_KMOD_NUM) f |= 0x20;
        if (m & SDL_KMOD_CAPS) f |= 0x40;
        set_ax(c, f);
        return 1;
    }
    }
    return 1;
}

/* bfwindows.h interface: TbBool is unsigned char */
/* S.EXE's shooter (s_exe.c) moves with the arrows and fires with Right
 * Ctrl or Numpad 0 (lbKeyOn 0x14fd1c, E0 keys at +0x80: 0x14fdb9 = E0 1D);
 * W A S D move too (as the arrows), Left Ctrl and the left mouse button
 * fire (as Right Ctrl, LbInputMouseButton). It has no typing. */
static unsigned s_exe_key(unsigned code)
{
    switch (code) {
    case 0x11: return 0x148;   /* W: up */
    case 0x1e: return 0x14b;   /* A: left */
    case 0x1f: return 0x150;   /* S: down */
    case 0x20: return 0x14d;   /* D: right */
    case 0x1d: return 0x11d;   /* Left Ctrl: Right Ctrl */
    }
    return code;
}

void LbInputKey(unsigned int set1_code, unsigned char pressed, unsigned char ascii)
{
    extern int g_s_exe_mode;
    if (g_s_exe_mode && s_exe_key(set1_code) != set1_code) {
        set1_code = s_exe_key(set1_code);
        ascii = 0;
    }
    if (pressed) bios_key_push(set1_code, ascii);
    kb_press_release(set1_code, pressed);
}

void LbInputMouseMove(long x, long y);
void LbInputMouseButton(int button, unsigned char pressed);

/* GWPORT_KEYS="ms:sc,ms:cX.Y,ms:mX.Y,...": for automated testing, at ms
 * milliseconds after start
 *   sc     press set-1 scancode sc (hex) and release it 500 ms later;
 *          "mod+sc" holds mod too (2a+2c = Shift+Z), "sc/N" holds N ms;
 *   cX.Y   move the mouse to screen pixel X,Y (decimal) and left-click
 *          (released 200 ms later);
 *   mX.Y   move the mouse to X,Y;
 *   xX.Y   the same with the right button;
 *   pX.Y / rX.Y  press / release the left button at X,Y (drag with m between);
 *   gX.Y.ms  glide the pointer to X,Y over ms milliseconds (one step per poll);
 *   vX.Y.ms  the same with the real pointer, in window coordinates (warped);
 *   wN     turn the mouse wheel N notches (positive = zoom in). */
/* ASCII for a set-1 scancode as typed on a US keyboard (0 if none) */
static unsigned char debug_key_ascii(unsigned sc, int shift)
{
    static const char *rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
    static const unsigned first[] = {0x02, 0x10, 0x1e, 0x2c};
    if (sc == 0x01) return 27;
    if (sc == 0x1C) return 13;
    if (sc == 0x39) return ' ';
    for (int r = 0; r < 4; r++)
        if (sc >= first[r] && sc < first[r] + strlen(rows[r])) {
            char ch = rows[r][sc - first[r]];
            return (unsigned char)(shift && ch >= 'a' ? ch - 32 : ch);
        }
    return 0;
}

static void debug_keys(void)
{
    static const char *p;
    static int init, held = -1;   /* scancode, or 0x100 / 0x101 = left / right button */
    static int held_mod = -1;     /* first key of a chord (e.g. Shift) */
    static uint64_t release_at;
    static uint64_t time_base;    /* "iADDR": the script's clock starts there */
    if (!init) {
        init = 1;
        p = getenv("GWPORT_KEYS");
        if (p && *p) lbMouseScripted = 1;   /* the real pointer would interfere */
    }
    if (held >= 0 && SDL_GetTicks() >= release_at) {
        if (held == 0x100) LbInputMouseButton(0, 0);
        else if (held == 0x101) LbInputMouseButton(1, 0);
        else LbInputKey((unsigned)held, 0, 0);
        if (held_mod >= 0) LbInputKey((unsigned)held_mod, 0, 0);
        held = held_mod = -1;
    }
    static int glide_on, glide_window, gx0, gy0, gx1, gy1;
    static uint64_t glide_t0, glide_ms;
    if (glide_on) {   /* "gX.Y.ms" / "vX.Y.ms": the pointer glides there, one step per poll */
        uint64_t t = SDL_GetTicks() - glide_t0;
        if (t >= glide_ms) t = glide_ms;
        long nx = gx0 + (long)((gx1 - gx0) * (double)t / glide_ms);
        long ny = gy0 + (long)((gy1 - gy0) * (double)t / glide_ms);
        if (glide_window) {
            int nw = 0;
            SDL_Window **ws = SDL_GetWindows(&nw);
            if (ws && nw > 0) SDL_WarpMouseInWindow(ws[0], (float)nx, (float)ny);
            SDL_free(ws);
        } else {
            LbInputMouseMove(nx, ny);
        }
        if (t >= glide_ms) glide_on = 0;
        else return;
    }
    while (held < 0 && p && *p) {
        unsigned ms, sc, sc2, hold = 500;
        int x, y, n;
        char op;
        if (sscanf(p, "%u:%n", &ms, &n) != 1) { p = NULL; break; }
        if (SDL_GetTicks() < ms + time_base) break;
        const char *q = p + n;
        unsigned long ifc;
        if (*q == 'i' && sscanf(q + 1, "%lx%n", &ifc, &n) == 1) {
            /* "iADDR": wait until interface ADDR (data offset, e.g. 84ad8 =
             * the main menu, 85e9a = the level) is in use; the later times
             * count from that moment (+ this entry's own time) */
            if (D32(0x157e8) != g_data_base + (uint32_t)ifc) break;
            q += 1 + n;
            time_base = SDL_GetTicks() - ms;
            gw_log("debug interface %05lx active at %u ms: times count from here", ifc, (unsigned)SDL_GetTicks());
        } else if (*q == 'w' && sscanf(q + 1, "%d%n", &x, &n) == 1) {
            q += 1 + n;
            gw_log("debug wheel %d at %u ms", x, ms);
            if (lbMouseWheel) lbMouseWheel((float)x);
        } else if (*q == 'k' && (q[1] == 'd' || q[1] == 'u') && sscanf(q + 2, "%u%n", &sc, &n) == 1) {
            /* "kdN" / "kuN": only the press or only the release (a hold) */
            int d = q[1] == 'd';
            q += 2 + n;
            gw_log("debug sdl key %u %s at %u ms", sc, d ? "down" : "up", ms);
            SDL_Event ev;
            SDL_zero(ev);
            ev.type = d ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            ev.key.scancode = (SDL_Scancode)sc;
            ev.key.down = d;
            /* a held Ctrl / Shift / Alt (224..230) also in SDL's modifier
             * state, which pushed events do not change (Ctrl+V: net.c) */
            static const SDL_Keymod mods[7] = {SDL_KMOD_LCTRL, SDL_KMOD_LSHIFT, SDL_KMOD_LALT, SDL_KMOD_LGUI,
                                               SDL_KMOD_RCTRL, SDL_KMOD_RSHIFT, SDL_KMOD_RALT};
            if (sc >= 224 && sc <= 230)
                SDL_SetModState(d ? (SDL_Keymod)(SDL_GetModState() | mods[sc - 224])
                                  : (SDL_Keymod)(SDL_GetModState() & ~mods[sc - 224]));
            SDL_PushEvent(&ev);
        } else if (*q == 'k' && sscanf(q + 1, "%u%n", &sc, &n) == 1) {
            /* "kN": press and release the key with SDL scancode N as SDL
             * events, like the keyboard (the port's own keys, hotkeys.c) */
            q += 1 + n;
            gw_log("debug sdl key %u at %u ms", sc, ms);
            for (int d = 1; d >= 0; d--) {
                SDL_Event ev;
                SDL_zero(ev);
                ev.type = d ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
                ev.key.scancode = (SDL_Scancode)sc;
                ev.key.down = d;
                SDL_PushEvent(&ev);
            }
        } else if ((*q == 'g' || *q == 'v') && sscanf(q + 1, "%d.%d.%u%n", &x, &y, &sc, &n) == 3) {
            glide_window = *q == 'v';
            q += 1 + n;
            gw_log("debug glide (%s) to %d,%d in %u ms at %u ms", glide_window ? "window" : "screen", x, y, sc, ms);
            if (glide_window) {   /* the real pointer, through the window mapping */
                float fx = 0, fy = 0;
                SDL_GetMouseState(&fx, &fy);
                gx0 = (int)fx;
                gy0 = (int)fy;
                lbMouseScripted = 0;
            } else {
                gx0 = (int)D32(LBD_MMOUSE_X);
                gy0 = (int)D32(LBD_MMOUSE_Y);
            }
            gx1 = x;
            gy1 = y;
            glide_t0 = SDL_GetTicks();
            glide_ms = sc ? sc : 1;
            glide_on = 1;
        } else if ((*q == 'P' || *q == 'R') && sscanf(q + 1, "%d.%d%n", &x, &y, &n) == 2) {
            /* press / release the left button with the real pointer at window X,Y:
             * an SDL event, through the window mapping like a real click */
            op = *q;
            q += 1 + n;
            gw_log("debug mouse (window) %c %d,%d at %u ms", op, x, y, ms);
            int nwin = 0;
            SDL_Window **wins = SDL_GetWindows(&nwin);
            if (wins && nwin > 0) {
                lbMouseScripted = 0;
                SDL_WarpMouseInWindow(wins[0], (float)x, (float)y);
                SDL_Event ev;
                SDL_zero(ev);
                ev.type = op == 'P' ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
                ev.button.windowID = SDL_GetWindowID(wins[0]);
                ev.button.button = SDL_BUTTON_LEFT;
                ev.button.down = op == 'P';
                ev.button.clicks = 1;
                ev.button.x = (float)x;
                ev.button.y = (float)y;
                SDL_PushEvent(&ev);
            }
            SDL_free(wins);
        } else if ((*q == 'p' || *q == 'r') && sscanf(q + 1, "%d.%d%n", &x, &y, &n) == 2) {
            op = *q;   /* press / release the left button at X,Y (drags) */
            q += 1 + n;
            gw_log("debug mouse %c %d,%d at %u ms", op, x, y, ms);
            LbInputMouseMove(x, y);
            LbInputMouseButton(0, op == 'p');
        } else if (*q == 'x' && sscanf(q + 1, "%d.%d%n", &x, &y, &n) == 2) {
            q += 1 + n;
            gw_log("debug mouse x %d,%d at %u ms", x, y, ms);
            LbInputMouseMove(x, y);
            LbInputMouseButton(1, 1);
            held = 0x101;
            release_at = SDL_GetTicks() + 200;
        } else if ((*q == 'c' || *q == 'm') && sscanf(q + 1, "%d.%d%n", &x, &y, &n) == 2) {
            op = *q;
            q += 1 + n;
            gw_log("debug mouse %c %d,%d at %u ms", op, x, y, ms);
            LbInputMouseMove(x, y);
            if (op == 'c') {
                LbInputMouseButton(0, 1);
                held = 0x100;
                release_at = SDL_GetTicks() + 200;
            }
        } else if (sscanf(q, "%x%n", &sc, &n) == 1) {
            /* "sc", "mod+sc" (chord) and an optional "/ms" hold time */
            q += n;
            if (*q == '+' && sscanf(q + 1, "%x%n", &sc2, &n) == 1) {
                q += 1 + n;
                LbInputKey(sc, 1, 0);
                held_mod = (int)sc;
                sc = sc2;
            }
            if (*q == '/' && sscanf(q + 1, "%u%n", &hold, &n) == 1)
                q += 1 + n;
            gw_log("debug key %02x at %u ms", sc, ms);
            LbInputKey(sc, 1, debug_key_ascii(sc, held_mod == 0x2a || held_mod == 0x36));
            held = (int)sc;
            release_at = SDL_GetTicks() + hold;
        } else {
            p = NULL;
            break;
        }
        p = q;
        if (*p == ',') p++;
    }
    if (lbMouseScripted && (!p || !*p) && held < 0)
        lbMouseScripted = 0;   /* script done: the real pointer again */
}

#define CUR_IFC        0x157e8
#define IFC_MAIN_MENU  0x84ad8   /* IFCTitle */
#define PEND_IFC       0x157ec
static void modern_poll(void);
/* S.EXE never calls LbInputPoll (GW.EXE's poll): s_exe.c calls this once
 * a frame, so a release held back above (the click's Ctrl, a quick tap)
 * still reaches the game. */
void input_frame_s(void);
void input_frame_s(void)
{
    int n = ndeferred;
    ndeferred = 0;
    npressed_now = 0;
    for (int i = 0; i < n; i++) kb_code(deferred[i], 0);
}

void LbInputPoll(void);
void LbInputPoll(void)
{
    int n = ndeferred;
    ndeferred = 0;
    npressed_now = 0;
    for (int i = 0; i < n; i++) kb_code(deferred[i], 0);
    debug_keys();
    extern void vid_autoload_poll(void);
    vid_autoload_poll();
    extern void hotkeys_poll(void);
    hotkeys_poll();
    extern void debugcmd_poll(void);
    debugcmd_poll();
    modern_poll();
    /* the campaign won (gamefix.c): the hidden game, opening with its
     * credits, once the main menu is up */
    extern volatile uint8_t gamefix_final_win;
    if (gamefix_final_win && D32(CUR_IFC) == g_data_base + IFC_MAIN_MENU && !D32(PEND_IFC)) {
        int s_exe_launch(void);
        gamefix_final_win = 0;
        gw_log("final win: starting the hidden game for its credits");
        s_exe_launch();
    }
}

/* ---------------------------------------------------------------- mouse */

static uint32_t mouse_handler, mouse_mask;
static int mouse_buttons;

int mouse_int33(CONTEXT *c)
{
    switch (AX(c)) {
    case 0x0000: /* reset: installed, 3 buttons */
    case 0x0021:
        set_ax(c, 0xFFFF);
        set_bx(c, 3);
        mouse_handler = 0;
        return 1;
    case 0x0003: /* position and buttons */
        set_bx(c, (uint16_t)mouse_buttons);
        set_cx(c, (uint16_t)D32(LBD_MMOUSE_X));
        set_dx(c, (uint16_t)D32(LBD_MMOUSE_Y));
        return 1;
    case 0x000C: /* event handler ES:EDX for the events in CX */
        mouse_handler = c->Edx;
        mouse_mask = CX(c);
        gw_log("int 33h: event handler %08lx mask %02x", c->Edx, mouse_mask);
        return 1;
    case 0x0001: case 0x0002: case 0x0004: case 0x0007: case 0x0008:
    case 0x000F: case 0x001A: case 0x001D:
        return 1;
    }
    gw_log("int 33h ax=%04x (ignored)", AX(c));
    return 1;
}

static void mouse_send(uint32_t mask, int dx_mickeys, int dy_mickeys)
{
    if (!mouse_handler || !(mask & mouse_mask)) return;
    /* the handler takes the motion as the change of SI/DI since the last event */
    D16(MOUSE_PREV_MICKEY_X) = 0;
    D16(MOUSE_PREV_MICKEY_Y) = 0;
    irq_invoke_regs((void *)(uintptr_t)mouse_handler, mask, (uint32_t)mouse_buttons, D32(LBD_MMOUSE_X),
                    D32(LBD_MMOUSE_Y), (uint32_t)(int16_t)dx_mickeys, (uint32_t)(int16_t)dy_mickeys);
}

static void mouse_move_raw(long x, long y);
static void modern_move(void);

void LbInputMouseMove(long x, long y)
{
    extern int g_s_exe_mode;
    if (g_s_exe_mode) return;   /* S.EXE (s_exe.c): keyboard only; this path is GW.EXE's mouse */
    mouse_move_raw(x, y);
    modern_move();
}

static int ptr_x, ptr_y;   /* the last position sent (the game applies it at its next poll) */

static void mouse_move_raw(long x, long y)
{
    ptr_x = (int)x;
    ptr_y = (int)y;
    /* The handler REPLACES the pending motion with each event's delta (it does
     * not add to it): it applies the motion at once unless the cursor is
     * locked (0x9ee5c or lbScreenDirectAccessActive), and then keeps only the
     * last event's delta until the game applies it. So the delta must always
     * be measured from MMouse, never from MMouse + pending. */
    int cx = (int)D32(LBD_MMOUSE_X), cy = (int)D32(LBD_MMOUSE_Y);
    int rx = (int)D32(MOUSE_RATIO_X), ry = (int)D32(MOUSE_RATIO_Y);
    if (rx <= 0) rx = 1;
    if (ry <= 0) ry = 1;
    int dx = ((int)x - cx) * rx, dy = ((int)y - cy) * ry;
    if (dx || dy) mouse_send(1, dx, dy);
}

static void mouse_button_raw(int button, unsigned char pressed)
{
    if (button < 0 || button > 2) return;
    if (pressed) mouse_buttons |= 1 << button; else mouse_buttons &= ~(1 << button);
    mouse_send(pressed ? 2u << (button * 2) : 4u << (button * 2), 0, 0);
}

/* Modern controls (GWPORT_CONTROLS=modern, launcher Options), as in
 * StarCraft, on the level's map only (the panel keeps v1.1's buttons). v1.1:
 * left selects and moves (left on ground = move there), right gives a
 * thing's order (collect a plant, enter a building) and right on ground
 * deselects. Modern:
 *   left on a thing      -> left  (select)
 *   left drag            -> left  (box selection, from where it started)
 *   left click on ground -> right (deselect)
 *   right on ground      -> left  (move)
 *   right on a thing     -> left  when it is an order on that thing: the
 *                           specialist's map action under the pointer
 *                           (0x85aa4 > 0: attack 8, study 9, ...), or a
 *                           creature selected and the thing another
 *                           player's (attack), or the pointer showing an
 *                           order for them (0x17450, e.g. a crab helping an
 *                           upgrade on your own building); else right
 *   right on a thing with a box group -> each member's own order there, as
 *                           if it were selected alone (group_orders; v1.1's
 *                           group order is one order for all, its specialists
 *                           only walk); nobody has one: as above
 *   left on a thing where v1.1's left is an order (a creature's order, the
 *                           specialist's map action, anything for a box
 *                           group) -> right, then left: v1.1's right on it
 *                           deselects them, the left then selects the thing
 *   a row armed in the specialist's panel list (a building, a plant zone,
 *   a ranger order; buildkeys.c) or a building being placed (MapDisplay
 *   flags bit 0x40): left places it as in v1.1; right unpicks the row only
 *   (the list's own unpick, the specialist stays selected; v1.1's right
 *   deselects him), and a right click on the ground within REPEAT_MS of
 *   that deselects.
 * A press decides what its release sends. A left press on ground waits:
 * moved more than DRAG_PX it becomes v1.1's left press where it started
 * (a box), released before that it is a right click. */
/* the rocket in front of the moon at the menu's top (640x480) */
#define ROCKET_X0 312
#define ROCKET_X1 362
#define ROCKET_Y0 52
#define ROCKET_Y1 92
#define IFC_LEVEL      0x85e9a
#define MAP_LEFT_EDGE  0x6cd8d   /* mapDisplay.leftEdge: 128, 0 while v1.1's Tab hides the panel */
#define GADGET_HIT     0x15816   /* s16: the level's gadget under the pointer, 5 = the map */
#define MD_FLAGS       0x6cd8c   /* MapDisplay +0x1c: bit 0x40 while a building is being placed */
#define MD_HOVER       0x6cd88   /* MapDisplay +0x18: the thing under the pointer (DrawMapSprites
                                    copies it there from +0x37, which PutThingInBucket fills) */
#define MAP_ACTION     0x85aa4   /* s8: the map action under the pointer for the selected
                                    specialist (6 plant zone, 8 attack, 9 study, 10 ranger
                                    order; -1 none); not reset when he is deselected */
#define SELECTED_THING 0x17434   /* Thing *: +6 kind (1 creature, 3 specialist, 4 building), +24 owner */
#define LOCAL_PLAYER   0x17431
#define GROUP_COUNT    0x85e1a   /* u16: things in the box group (GroupSelect +0x264) */
#define POINTER_ANIM   0x17450   /* the pointer's animation row (table *0x8590c); 0 = the arrow */
#define DRAG_PX 4
#define REPEAT_MS 1500

int buildkeys_cancel(void);
int buildkeys_armed(void);
static Uint64 cancelled_at;              /* a right click unpicked a building */

static int modern = -1;
static int sent_as[3] = {-1, -1, -1};   /* per real button: what its press sent */
static int left_wait, wait_x, wait_y;
static int right_up_due;                 /* a synthetic right click's release, next poll */
static int sel_stage, sel_up_early, left_up_due;   /* left on a creature order: right, then left */

int queue_shift_override(void);   /* queue.c */

static int modern_on_map(void)
{
    if (modern < 0) {
        const char *e = getenv("GWPORT_CONTROLS");
        modern = e && !_stricmp(e, "modern");
        if (modern) gw_log("controls: modern (right click moves, left click on ground deselects)");
    }
    if (!(modern && D32(CUR_IFC) == g_data_base + IFC_LEVEL && !D32(PEND_IFC)
          && (int16_t)D16(GADGET_HIT) == 5))
        return 0;
    /* v0.9.79: the gadget hit is the game's, made at its last turn for the
     * pointer it had then; the pointer sent since may be over the panel
     * (moved there and clicked before the next turn): not the map then,
     * else the click counted as ground and deselected (bugs.md) */
    int left = (int16_t)D16(MAP_LEFT_EDGE);
    return !(left > 0 && ptr_x < left && ptr_y < 480);
}

/* a right click on the hovered thing is an order (v1.1's left on it): for
 * a specialist when his map action shows one; for creatures (one, or a box
 * group: GroupSelect at data 0x85bb6, GWRecomp grouppad.hpp, count at +0x264
 * = 0x85e1a; the single selection is empty then) on another player's
 * creature, specialist or building (attack) and on any plant (eat, or chop
 * down for mules) */
static int modern_order(uint32_t hover)
{
    const uint8_t *sel = (const uint8_t *)(uintptr_t)D32(SELECTED_THING);
    const uint8_t *h = (const uint8_t *)(uintptr_t)hover;
    uint8_t me = D8(LOCAL_PLAYER);
    int creatures;
    if (sel) {
        if (sel[24] != me) return 0;
        if (sel[6] == 3) return (int8_t)D8(MAP_ACTION) > 0;
        creatures = sel[6] == 1;
    } else creatures = D16(GROUP_COUNT) > 0;
    if (!creatures) return 0;
    if (h[6] == 2 || D32(POINTER_ANIM)) return 1;
    return h[24] != me && (h[6] == 1 || h[6] == 3 || h[6] == 4);
}

/* A box group's right click on a thing (modern): every member gets the
 * order it would get there if it were selected alone (v1.1 gives a group
 * one order, the one its first creature has, and the specialists only walk
 * there: crabs and an engineer on your own building did nothing). Asked
 * with the game's own functions: Creature 0x44dd0 (thing, target, ctrl, 0;
 * the creature pad 0x5e5ae) and the specialist's map action 0x2d470 (spec,
 * target, list armed 0, ctrl, stack 0; the map action pad 0x5d490). The
 * orders are the packets those pads write (0x5e67f, 0x5d51a..0x5dae4), one
 * a turn: modern_turn puts the next one in our turn record when the turn
 * has none of its own, so network games get them too. */
#define GROUP_SELECT   0x85bb6   /* +4 s16 x 300 creature indices, +0x264 count */
#define GROUP_SPECS    0x85e1c   /* u8: specialists in the group (+0x266) */
#define GROUP_SPEC_BITS 0x85e23  /* u8: bit i = PlSpec player +4 + i (+0x26d) */
#define CRE_TABLE      0x52f86
#define CRE_SIZE       124
#define SPEC_TABLE     0x622d6
#define SPEC_SIZE      200
#define PLAYERS        0x17a3c
#define PLAYER_SIZE    0x70d
#define TURN_RECORDS   0x179c0   /* 13 bytes a player; +0x0a action, 0 = none */
#define F_CRE_ACTION   0x44dd0
#define F_SPEC_ACTION  0x2d470
#define F_TURN_PACKETS 0x83010   /* the turn's exchange and process_packets */
#define TURN_CALL      0x8289b

uint32_t wc_call5(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx, uint32_t s1);

static uint8_t order_q[64][11];
static int oq_head, oq_tail;

int queue_take(const uint8_t *p);       /* queue.c: Shift+click order queues */
int queue_release(uint8_t *rec);
void queue_reset(void);

static int in_group(void)
{
    return !D32(SELECTED_THING) && (D16(GROUP_COUNT) || D8(GROUP_SPECS));
}

static void order_put(uint8_t type, int16_t w0, int16_t w1, int16_t w2, int16_t w3)
{
    if ((oq_tail + 1) % 64 == oq_head) return;
    uint8_t *p = order_q[oq_tail];
    memset(p, 0, 11);
    memcpy(p, &w0, 2); memcpy(p + 2, &w1, 2); memcpy(p + 4, &w2, 2); memcpy(p + 6, &w3, 2);
    p[10] = type;
    if (queue_take(p)) return;   /* Shift: the unit's own queue */
    oq_tail = (oq_tail + 1) % 64;
}

/* the packet a lone specialist's click sends for map action act on target
 * h, or 0 when it is not an order on a thing (zones and lists stay with the
 * panel) */
static int spec_order(const uint8_t *s, const uint8_t *h, int act)
{
    int16_t me = *(const int16_t *)(s + 0xf), ti = *(const int16_t *)(h + 0xf), kind = (int8_t)h[6];
    int cls = ((const uint8_t *)(uintptr_t)*(const uint32_t *)(s + 0xc0))[0x16];
    if (act == 0xe) { order_put(5, me, 0xe00, (int16_t)((ti << 8) | (kind & 0xff)), 0); return 1; }
    switch (cls) {
    case 0:   /* engineer: 1 repair, 4 upgrade */
        if (act == 1) { order_put(5, me, 0x10b, (int16_t)(ti << 8), 0); return 1; }
        if (act == 4) { order_put(5, me, 0x40a, (int16_t)(ti << 8), 0); return 1; }
        return 0;
    case 2:   /* geneticist: 8 on a creature, 9 on a creature or a specialist */
        if (act == 8 && kind == 1) { order_put(5, me, 3, ti, kind); return 1; }
        if (act == 9 && (kind == 1 || kind == 3)) { order_put(5, me, 0x103, ti, kind); return 1; }
        return 0;
    case 3:   /* ranger: on a creature or a specialist (10 is the zone list) */
        if (act != 10 && (kind == 1 || kind == 3)) {
            order_put(5, me, (int16_t)(((act - 10) << 8) | 3), ti, kind);
            return 1;
        }
        return 0;
    }
    return 0;
}

/* creatures of the group with no order on the target yet: a creature's
 * order can depend on a specialist's (crabs help an upgrade only once the
 * engineer is upgrading), so they are asked again every turn until
 * WAIT_MS has passed or the next click on the map */
#define WAIT_MS 15000
static struct { int16_t cre; uint32_t target; } waiting[300];
static int n_waiting;
static Uint64 waiting_until;
static uint32_t waiting_ctrl;

static void modern_forget_waiting(void) { n_waiting = 0; }

/* the creature's order on target now (0 = none) */
static int cre_action(uint8_t *c, uint32_t target, uint32_t ctrl)
{
    if (c[6] != 1 || c[24] != D8(LOCAL_PLAYER)) return 0;
    return (int8_t)wc_call(CODE(F_CRE_ACTION), (uint32_t)(uintptr_t)c, target, ctrl, 0);
}

static void cre_order(uint8_t *c, uint32_t target, int act)
{
    const uint8_t *h = (const uint8_t *)(uintptr_t)target;
    order_put(0x17, *(int16_t *)(c + 0xf), (int8_t)h[6], *(const int16_t *)(h + 0xf), (int16_t)act);
}

/* queue every member's own order on h (the specialists' first); returns
 * how many, 0 = none now (then nobody waits either) */
static int group_orders(uint32_t hover)
{
    const uint8_t *h = (const uint8_t *)(uintptr_t)hover;
    uint8_t me = D8(LOCAL_PLAYER);
    uint32_t ctrl = D8(0x9cb0d) || D8(0x9cb8d);   /* lbKeyOn: either Ctrl */
    int n = 0, nc = D16(GROUP_COUNT), wait = 0;
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)me * PLAYER_SIZE);
    uint8_t bits = D8(GROUP_SPEC_BITS);
    oq_head = oq_tail;
    n_waiting = 0;
    for (int i = 0; i < 5; i++) {
        if (!(bits & (1 << i))) continue;
        int si = (int8_t)pl[4 + i];
        if (si < 0 || si >= 20) continue;
        uint8_t *s = (uint8_t *)DPTR(SPEC_TABLE + (uint32_t)si * SPEC_SIZE);
        if (s[6] != 3 || s[24] != me || s == h || (s[0x71] & 0x10) || !(s[0x70] & 1)) continue;
        int act = (int8_t)wc_call5(CODE(F_SPEC_ACTION), (uint32_t)(uintptr_t)s, hover, 0, ctrl, 0);
        if (act >= 0) n += spec_order(s, h, act);
    }
    const int16_t *list = (const int16_t *)DPTR(GROUP_SELECT + 4);
    for (int i = 0; i < nc && i < 300; i++) {
        if (list[i] < 0 || list[i] >= 300) continue;
        uint8_t *c = (uint8_t *)DPTR(CRE_TABLE + (uint32_t)list[i] * CRE_SIZE);
        if (c == h || c[6] != 1 || c[24] != me) continue;
        int act = cre_action(c, hover, ctrl);
        if (act > 0) { cre_order(c, hover, act); n++; }
        else { waiting[wait].cre = list[i]; waiting[wait].target = hover; wait++; }
    }
    if (n) {
        n_waiting = wait;
        waiting_until = SDL_GetTicks() + WAIT_MS;
        waiting_ctrl = ctrl;
        gw_log("modern: group order on a thing (kind %d): %d member orders, %d waiting", h[6], n, wait);
    }
    return n;
}

/* the call of the turn's exchange (0x8289b): our next queued order goes in
 * our turn record when the turn has none; then a waiting creature that has
 * an order now */
/* debug `packets on`: log our turn record's order each turn it has one */
int packet_log;
uint32_t modern_turn(uint32_t a, uint32_t d, uint32_t b, uint32_t c);
uint32_t modern_turn(uint32_t a, uint32_t d, uint32_t b, uint32_t c)
{
    if (D32(CUR_IFC) != g_data_base + IFC_LEVEL) { oq_head = oq_tail; n_waiting = 0; queue_reset(); }
    {   /* the game's own order this turn, given with Shift: into the unit's queue */
        uint8_t *rec = (uint8_t *)DPTR(TURN_RECORDS + (uint32_t)D8(LOCAL_PLAYER) * 13);
        if (rec[10] && queue_take(rec)) rec[10] = 0;
    }
    if (n_waiting && SDL_GetTicks() > waiting_until) n_waiting = 0;
    if (oq_head == oq_tail && n_waiting) {
        for (int i = 0; i < n_waiting; i++) {
            uint8_t *cr = (uint8_t *)DPTR(CRE_TABLE + (uint32_t)waiting[i].cre * CRE_SIZE);
            int act = cre_action(cr, waiting[i].target, waiting_ctrl);
            if (act <= 0) continue;
            cre_order(cr, waiting[i].target, act);
            waiting[i] = waiting[--n_waiting];
            gw_log("modern: waiting creature %d has order %d now", (int)((cr - (uint8_t *)DPTR(CRE_TABLE)) / CRE_SIZE), act);
            break;
        }
    }
    if (oq_head != oq_tail) {
        uint8_t *rec = (uint8_t *)DPTR(TURN_RECORDS + (uint32_t)D8(LOCAL_PLAYER) * 13);
        if (!rec[10]) {
            memcpy(rec, order_q[oq_head], 11);
            oq_head = (oq_head + 1) % 64;
        }
    }
    if (oq_head == oq_tail) {   /* a queued order whose unit is free now */
        uint8_t *rec = (uint8_t *)DPTR(TURN_RECORDS + (uint32_t)D8(LOCAL_PLAYER) * 13);
        if (!rec[10]) queue_release(rec);
    }
    if (packet_log) {
        const uint8_t *rec = (const uint8_t *)DPTR(TURN_RECORDS + (uint32_t)D8(LOCAL_PLAYER) * 13);
        if (rec[10]) {
            const int16_t *w = (const int16_t *)rec;
            gw_log("packet: turn %lu type 0x%02x  %d %d %d %d (0x%04x 0x%04x 0x%04x 0x%04x) +8 %02x %02x +11 %02x %02x",
                (unsigned long)D32(0x17472), rec[10], w[0], w[1], w[2], w[3], (uint16_t)w[0], (uint16_t)w[1], (uint16_t)w[2],
                (uint16_t)w[3], rec[8], rec[9], rec[11], rec[12]);
        }
    }
    return GAME_CALL(F_TURN_PACKETS, a, d, b, c);
}

/* debug `groupact`: each member's order on the thing under the pointer, as
 * group_orders would ask it, without sending anything */
void modern_group_actions(void (*out)(const char *fmt, ...));
void modern_group_actions(void (*out)(const char *fmt, ...))
{
    uint32_t hover = D32(MD_HOVER);
    if (!hover) { out("groupact: no thing under the pointer"); return; }
    if (!in_group()) { out("groupact: no box group"); return; }
    uint8_t me = D8(LOCAL_PLAYER);
    const uint8_t *pl = (const uint8_t *)DPTR(PLAYERS + (uint32_t)me * PLAYER_SIZE);
    uint8_t bits = D8(GROUP_SPEC_BITS);
    for (int i = 0; i < 5; i++) {
        if (!(bits & (1 << i))) continue;
        int si = (int8_t)pl[4 + i];
        if (si < 0 || si >= 20) continue;
        uint8_t *s = (uint8_t *)DPTR(SPEC_TABLE + (uint32_t)si * SPEC_SIZE);
        if (s[6] != 3) continue;
        int act = (int8_t)wc_call5(CODE(F_SPEC_ACTION), (uint32_t)(uintptr_t)s, hover, 0, 0, 0);
        int cls = ((const uint8_t *)(uintptr_t)*(const uint32_t *)(s + 0xc0))[0x16];
        out("groupact: spec %d (class %d): map action %d", si, cls, act);
    }
    const int16_t *list = (const int16_t *)DPTR(GROUP_SELECT + 4);
    for (int i = 0; i < D16(GROUP_COUNT) && i < 300; i++) {
        if (list[i] < 0 || list[i] >= 300) continue;
        uint8_t *c = (uint8_t *)DPTR(CRE_TABLE + (uint32_t)list[i] * CRE_SIZE);
        out("groupact: creature %d: order %d", list[i], cre_action(c, hover, 0));
    }
    out("groupact: %d creatures waiting for an order", n_waiting);
}

void modern_install(void);
void modern_install(void)
{
    extern char wct_modern_turn[];
    hook_call(TURN_CALL, wct_modern_turn, F_TURN_PACKETS);
}

/* a left click on h selects it (v1.1's right first, which deselects) where
 * v1.1's left would give an order: a creature's order, a specialist's map
 * action, any thing for a box group */
static int modern_left_selects(uint32_t hover)
{
    const uint8_t *sel = (const uint8_t *)(uintptr_t)D32(SELECTED_THING);
    if (!sel) return in_group();
    if (sel[24] != D8(LOCAL_PLAYER)) return 0;
    if (sel[6] == 1) return modern_order(hover);
    if (sel[6] == 3) return (int8_t)D8(MAP_ACTION) > 0;
    return 0;
}

static void modern_move(void)
{
    if (!left_wait) return;
    int x = ptr_x, y = ptr_y;
    if (abs(x - wait_x) <= DRAG_PX && abs(y - wait_y) <= DRAG_PX) return;
    left_wait = 0;
    sent_as[0] = 0;   /* a box from where the press was */
    mouse_move_raw(wait_x, wait_y);
    mouse_button_raw(0, 1);
    mouse_move_raw(x, y);
}

static void modern_poll(void)
{
    if (right_up_due) {
        right_up_due = 0;
        mouse_button_raw(1, 0);
    }
    if (left_up_due) {
        left_up_due = 0;
        mouse_button_raw(0, 0);
    }
    if (sel_stage == 1) {          /* the deselecting right click's release */
        sel_stage = 2;
        mouse_button_raw(1, 0);
    } else if (sel_stage == 2) {   /* then the left press that selects */
        sel_stage = 0;
        mouse_button_raw(0, 1);
        if (sel_up_early) { sel_up_early = 0; left_up_due = 1; }
    }
}

void LbInputMouseButton(int button, unsigned char pressed)
{
    extern int g_s_exe_mode;
    if (g_s_exe_mode) {   /* the shooter: left fires (Ctrl), see s_exe_key */
        if (button == 0) kb_press_release(0x11d, pressed);   /* Right Ctrl */
        return;
    }
    if (button < 0 || button > 2) return;
    if (!pressed) {
        if (button == 0 && left_wait) {   /* a click on the ground: deselect */
            left_wait = 0;
            sent_as[0] = -1;
            mouse_button_raw(1, 1);
            right_up_due = 1;
            return;
        }
        if (button == 0 && sel_stage) { sel_up_early = 1; sent_as[0] = -1; return; }
        if (sent_as[button] == -2) { sent_as[button] = -1; return; }   /* swallowed */
        int b = sent_as[button] >= 0 ? sent_as[button] : button;
        sent_as[button] = -1;
        mouse_button_raw(b, 0);
        return;
    }
    int b = button;
    /* the main menu's rocket, in front of the moon: the hidden game (s_exe.c) */
    if (button == 0 && D32(CUR_IFC) == g_data_base + IFC_MAIN_MENU && !D32(PEND_IFC)) {
        int x = ptr_x, y = ptr_y;   /* the game takes it over at its next poll */
        int s_exe_launch(void);
        if (x >= ROCKET_X0 && x <= ROCKET_X1 && y >= ROCKET_Y0 && y <= ROCKET_Y1 && s_exe_launch()) {
            sent_as[0] = -2;   /* swallowed, and its release */
            return;
        }
    }
    /* right with a building armed: unpicked (modern); classic too with
     * Shift held (v1.1's right would deselect him) */
    int on_modern = modern_on_map();    /* sets modern */
    int shift_classic = !modern && queue_shift_override() && D32(CUR_IFC) == g_data_base + IFC_LEVEL
                        && !D32(PEND_IFC) && (int16_t)D16(GADGET_HIT) == 5;
    if (button == 1 && pressed && (on_modern || shift_classic) && buildkeys_cancel()) {
        sent_as[1] = -2;
        cancelled_at = SDL_GetTicks();
        return;
    }
    int repeat = cancelled_at && SDL_GetTicks() - cancelled_at < REPEAT_MS;
    if (pressed) cancelled_at = 0;
    if (button < 2 && modern_on_map()) modern_forget_waiting();
    if (button < 2 && modern_on_map() && !(D8(MD_FLAGS) & 0x40) && !buildkeys_armed()) {
        uint32_t hover = D32(MD_HOVER);
        if (button == 0 && !hover) {
            /* bugs.md "can't pick a building with the mouse": the click
             * counts as ground (it deselects) though the pointer is where
             * the panel is, or the panel is hidden (v1.1's Tab). Logged
             * with the state, to find the cause the next time */
            int left = (int16_t)D16(MAP_LEFT_EDGE);
            if (left == 0 || (ptr_x < left && ptr_y < 480)) {
                const uint8_t *ol = (const uint8_t *)DPTR(0x8595f);
                uint32_t mp = D32(0x17668);
                const int16_t *m = mp ? (const int16_t *)(uintptr_t)mp : NULL;
                gw_log("modern: ground click in the panel's place: pointer %d,%d, game's %d,%d, leftEdge %d, "
                       "gadget %d, list mode %d slide %d locked %d, MapDisplay flags %02x",
                       ptr_x, ptr_y, m ? m[0] : -1, m ? m[1] : -1, left, (int16_t)D16(GADGET_HIT),
                       ol[4], (int8_t)ol[0x4e], D8(0x69f0) & 1, D8(MD_FLAGS));
            }
            left_wait = 1;
            wait_x = ptr_x;
            wait_y = ptr_y;
            return;
        }
        if (button == 0 && hover && !sel_stage && modern_left_selects(hover)) {
            sel_stage = 1;
            sent_as[0] = 0;
            mouse_button_raw(1, 1);
            return;
        }
        if (button == 1 && hover && in_group() && group_orders(hover)) {
            sent_as[1] = -2;   /* the orders go out with the next turns */
            return;
        }
        if (button == 1)   /* repeat: v1.1's deselect */
            b = hover ? (modern_order(hover) ? 0 : 1) : repeat ? 1 : 0;
    }
    sent_as[button] = b;
    mouse_button_raw(b, 1);
}

void LbInputQuit(void)
{
    gw_log("window closed");
    gw_exit(0);
}
