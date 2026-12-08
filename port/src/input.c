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

#include <SDL3/SDL.h>

#include "er.h"
#include "game.h"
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
void LbInputKey(unsigned int set1_code, unsigned char pressed, unsigned char ascii)
{
    if (pressed) bios_key_push(set1_code, ascii);
    kb_press_release(set1_code, pressed);
}

void LbInputMouseMove(long x, long y);
void LbInputMouseButton(int button, unsigned char pressed);

/* GWPORT_KEYS="ms:sc,ms:cX.Y,ms:mX.Y,...": for automated testing, at ms
 * milliseconds after start
 *   sc     press set-1 scancode sc (hex) and release it 500 ms later;
 *   cX.Y   move the mouse to screen pixel X,Y (decimal) and left-click
 *          (released 200 ms later);
 *   mX.Y   move the mouse to X,Y. */
static void debug_keys(void)
{
    static const char *p;
    static int init, held = -1;   /* scancode, or 0x100 = left button */
    static uint64_t release_at;
    if (!init) {
        init = 1;
        p = getenv("GWPORT_KEYS");
    }
    if (held >= 0 && SDL_GetTicks() >= release_at) {
        if (held == 0x100) LbInputMouseButton(0, 0);
        else LbInputKey((unsigned)held, 0, 0);
        held = -1;
    }
    while (held < 0 && p && *p) {
        unsigned ms, sc;
        int x, y, n;
        char op;
        if (sscanf(p, "%u:%n", &ms, &n) != 1) { p = NULL; break; }
        if (SDL_GetTicks() < ms) break;
        const char *q = p + n;
        if ((*q == 'c' || *q == 'm') && sscanf(q + 1, "%d.%d%n", &x, &y, &n) == 2) {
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
            q += n;
            gw_log("debug key %02x at %u ms", sc, ms);
            LbInputKey(sc, 1, sc == 1 ? 27 : sc == 0x1C ? 13 : sc == 0x39 ? ' ' : 0);
            held = (int)sc;
            release_at = SDL_GetTicks() + 500;
        } else {
            p = NULL;
            break;
        }
        p = q;
        if (*p == ',') p++;
    }
}

void LbInputPoll(void);
void LbInputPoll(void)
{
    int n = ndeferred;
    ndeferred = 0;
    npressed_now = 0;
    for (int i = 0; i < n; i++) kb_code(deferred[i], 0);
    debug_keys();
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

void LbInputMouseMove(long x, long y)
{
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

void LbInputMouseButton(int button, unsigned char pressed)
{
    if (button < 0 || button > 2) return;
    if (pressed) mouse_buttons |= 1 << button; else mouse_buttons &= ~(1 << button);
    mouse_send(pressed ? 2u << (button * 2) : 4u << (button * 2), 0, 0);
}

void LbInputQuit(void)
{
    gw_log("window closed");
    gw_exit(0);
}
