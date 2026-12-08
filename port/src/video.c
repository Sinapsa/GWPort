/* SDL3 video and input, replacing the Bullfrog library's VGA/VESA screen code.
 *
 * The game draws into its work screen (lbDisplay.WScreen) and LbScreenSwap
 * copies that to the physical screen. Under DOS the physical screen was VGA
 * memory at 0xA0000; here it is a buffer of ours, which we turn into an SDL
 * texture through the current palette.
 *
 * Input stays on the game's own DOS-level code: key presses become IRQ1
 * interrupts delivered to its int 9 handler (which reads port 0x60), and mouse
 * events go to the event handler it registered with the int 33h driver. */
#include <SDL3/SDL.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hook.h"
#include "trap.h"

/* lbDisplay (TbDisplayStruct) in GW.EXE v1.1 object 3 */
#define LBD_PHYS_SCREEN   0x9ca58
#define LBD_WSCREEN       0x9ca5c
#define LBD_PHYS_W        0x9ca70
#define LBD_PHYS_H        0x9ca74
#define LBD_GFX_W         0x9ca78
#define LBD_GFX_H         0x9ca7c
#define LBD_MMOUSE_X      0x9caa8
#define LBD_MMOUSE_Y      0x9caac
#define LBD_DRAW_FLAGS    0x9cab8   /* u16 */
#define LBD_OLD_MODE      0x9caba   /* u16 */
#define LBD_SCREEN_MODE   0x9cabc   /* u16 */
#define LBD_VESA_SETUP    0x9cabe   /* u8 */
#define LBD_DRAW_COLOUR   0x9cac9   /* u8 */
#define SCREEN_INITIALISED 0x9cd30  /* u32 */

/* lbScreenModeInfo[]: 38-byte entries */
#define MODE_TABLE        0x7bac
#define MODE_ENTRY        38
#define MODE_COUNT        28
#define MI_W(m)     D16(MODE_TABLE + (m) * MODE_ENTRY + 0)
#define MI_H(m)     D16(MODE_TABLE + (m) * MODE_ENTRY + 2)
#define MI_BPP(m)   D16(MODE_TABLE + (m) * MODE_ENTRY + 4)
#define MI_AVAIL(m) D32(MODE_TABLE + (m) * MODE_ENTRY + 6)
#define MI_VMODE(m) D32(MODE_TABLE + (m) * MODE_ENTRY + 10)
#define MODES_SCANNED 0x9ca54

/* mouse library state */
#define MOUSE_RATIO_X     0x9de4c
#define MOUSE_RATIO_Y     0x9de50
#define MOUSE_PREV_MICKEY_X 0x9ee64 /* s16, the SI of the previous event */
#define MOUSE_PREV_MICKEY_Y 0x9ee66
#define MOUSE_PENDING_X   0x9ee68
#define MOUSE_PENDING_Y   0x9ee6c
#define MOUSE_PENDING     0x9ee70

/* library functions (code offsets) */
#define FN_SET_GRAPHICS_WINDOW 0x86338
#define FN_MODE_AVAILABLE      0x86300
#define FN_MOUSE_SUSPEND       0x91cf8
#define FN_MOUSE_PLACE         0x916f0
#define FN_MOUSE_REMOVE        0x91824
#define FN_3D_WINDOW           0xaaf10

#define MAX_W 1600
#define MAX_H 1200

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static int tex_w, tex_h;
static uint8_t *physical;          /* the "video memory" */
static uint8_t dac[768];           /* VGA DAC, 6 bits per component */
static uint32_t pal32[256];
static int dac_write, dac_read;
static int palette_dirty;

/* ---------------------------------------------------------------- palette */

static void dac_to_pal32(int i)
{
    uint32_t r = dac[i * 3] & 63, g = dac[i * 3 + 1] & 63, b = dac[i * 3 + 2] & 63;
    pal32[i] = 0xFF000000u | ((r << 2 | r >> 4) << 16) | ((g << 2 | g >> 4) << 8) | (b << 2 | b >> 4);
}

int video_port_in(uint16_t port, uint32_t *value)
{
    switch (port) {
    case 0x3C7: *value = 3; return 1;           /* DAC state: read mode */
    case 0x3C8: *value = dac_write / 3; return 1;
    case 0x3C9: *value = dac[dac_read]; dac_read = (dac_read + 1) % 768; return 1;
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
        dac[dac_write] = value & 63;
        if (dac_write % 3 == 2) {
            dac_to_pal32(dac_write / 3);
            palette_dirty = 1;
        }
        dac_write = (dac_write + 1) % 768;
        return 1;
    case 0x3C6: return 1;
    }
    return 0;
}

/* ----------------------------------------------------------------- output */

static int logical_h(int h) { return h == 200 || h == 400 ? h * 6 / 5 : h; }  /* 4:3 for 320x200, 640x400 */

/* GWPORT_SHOTS=1: save the screen as shotNN.bmp in the game folder every
 * 3 seconds, for checking output without looking at the window. */
static void debug_shot(int w, int h)
{
    static int enabled = -1, n;
    static uint64_t last;
    if (enabled < 0) enabled = getenv("GWPORT_SHOTS") != NULL;
    if (!enabled || n >= 40) return;
    uint64_t now = SDL_GetTicks();
    if (now - last < 3000) return;
    last = now;
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
    if (!s) return;
    for (int y = 0; y < h; y++) {
        uint32_t *dst = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch);
        for (int x = 0; x < w; x++) dst[x] = pal32[physical[y * w + x]];
    }
    char name[32];
    snprintf(name, sizeof(name), "shot%02d.bmp", n++);
    SDL_SaveBMP(s, name);
    SDL_DestroySurface(s);
}

static void present(void)
{
    if (!renderer || !physical) return;
    int w = (int)D32(LBD_PHYS_W), h = (int)D32(LBD_PHYS_H);
    if (w <= 0 || h <= 0 || w > MAX_W || h > MAX_H) return;
    if (!texture || tex_w != w || tex_h != h) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        tex_w = w;
        tex_h = h;
        SDL_SetRenderLogicalPresentation(renderer, w, logical_h(h), SDL_LOGICAL_PRESENTATION_LETTERBOX);
    }
    void *pixels;
    int pitch;
    if (SDL_LockTexture(texture, NULL, &pixels, &pitch)) {
        const uint8_t *src = physical;
        for (int y = 0; y < h; y++) {
            uint32_t *dst = (uint32_t *)((uint8_t *)pixels + y * pitch);
            for (int x = 0; x < w; x++) dst[x] = pal32[src[x]];
            src += w;
        }
        SDL_UnlockTexture(texture);
    }
    palette_dirty = 0;
    debug_shot(w, h);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    SDL_RenderTexture(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

/* ------------------------------------------------------------------ input */

static uint8_t port60;
static uint32_t mouse_handler, mouse_mask;
static int mouse_buttons;

int input_port_in(uint16_t port, uint32_t *value)
{
    if (port == 0x60) { *value = port60; return 1; }
    if (port == 0x61) { *value = 0; return 1; }
    if (port == 0x64) { *value = 0; return 1; }
    return 0;
}

static void kb_byte(uint8_t b)
{
    uint32_t h = dos_get_vector(0x09);
    port60 = b;
    if (h) irq_invoke((void *)(uintptr_t)h);
}

/* SDL scancode -> PC set 1 make code; 0x100 marks an E0-prefixed key */
static uint16_t set1_code(SDL_Scancode s)
{
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) return 0x3B + (s - SDL_SCANCODE_F1);
    switch (s) {
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_1: return 0x02; case SDL_SCANCODE_2: return 0x03; case SDL_SCANCODE_3: return 0x04;
    case SDL_SCANCODE_4: return 0x05; case SDL_SCANCODE_5: return 0x06; case SDL_SCANCODE_6: return 0x07;
    case SDL_SCANCODE_7: return 0x08; case SDL_SCANCODE_8: return 0x09; case SDL_SCANCODE_9: return 0x0A;
    case SDL_SCANCODE_0: return 0x0B;
    case SDL_SCANCODE_MINUS: return 0x0C; case SDL_SCANCODE_EQUALS: return 0x0D;
    case SDL_SCANCODE_BACKSPACE: return 0x0E; case SDL_SCANCODE_TAB: return 0x0F;
    case SDL_SCANCODE_Q: return 0x10; case SDL_SCANCODE_W: return 0x11; case SDL_SCANCODE_E: return 0x12;
    case SDL_SCANCODE_R: return 0x13; case SDL_SCANCODE_T: return 0x14; case SDL_SCANCODE_Y: return 0x15;
    case SDL_SCANCODE_U: return 0x16; case SDL_SCANCODE_I: return 0x17; case SDL_SCANCODE_O: return 0x18;
    case SDL_SCANCODE_P: return 0x19;
    case SDL_SCANCODE_LEFTBRACKET: return 0x1A; case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
    case SDL_SCANCODE_RETURN: return 0x1C; case SDL_SCANCODE_LCTRL: return 0x1D;
    case SDL_SCANCODE_A: return 0x1E; case SDL_SCANCODE_S: return 0x1F; case SDL_SCANCODE_D: return 0x20;
    case SDL_SCANCODE_F: return 0x21; case SDL_SCANCODE_G: return 0x22; case SDL_SCANCODE_H: return 0x23;
    case SDL_SCANCODE_J: return 0x24; case SDL_SCANCODE_K: return 0x25; case SDL_SCANCODE_L: return 0x26;
    case SDL_SCANCODE_SEMICOLON: return 0x27; case SDL_SCANCODE_APOSTROPHE: return 0x28;
    case SDL_SCANCODE_GRAVE: return 0x29; case SDL_SCANCODE_LSHIFT: return 0x2A;
    case SDL_SCANCODE_BACKSLASH: return 0x2B;
    case SDL_SCANCODE_Z: return 0x2C; case SDL_SCANCODE_X: return 0x2D; case SDL_SCANCODE_C: return 0x2E;
    case SDL_SCANCODE_V: return 0x2F; case SDL_SCANCODE_B: return 0x30; case SDL_SCANCODE_N: return 0x31;
    case SDL_SCANCODE_M: return 0x32;
    case SDL_SCANCODE_COMMA: return 0x33; case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35; case SDL_SCANCODE_RSHIFT: return 0x36;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x37; case SDL_SCANCODE_LALT: return 0x38;
    case SDL_SCANCODE_SPACE: return 0x39; case SDL_SCANCODE_CAPSLOCK: return 0x3A;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45; case SDL_SCANCODE_SCROLLLOCK: return 0x46;
    case SDL_SCANCODE_KP_7: return 0x47; case SDL_SCANCODE_KP_8: return 0x48; case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_MINUS: return 0x4A;
    case SDL_SCANCODE_KP_4: return 0x4B; case SDL_SCANCODE_KP_5: return 0x4C; case SDL_SCANCODE_KP_6: return 0x4D;
    case SDL_SCANCODE_KP_PLUS: return 0x4E;
    case SDL_SCANCODE_KP_1: return 0x4F; case SDL_SCANCODE_KP_2: return 0x50; case SDL_SCANCODE_KP_3: return 0x51;
    case SDL_SCANCODE_KP_0: return 0x52; case SDL_SCANCODE_KP_PERIOD: return 0x53;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
    case SDL_SCANCODE_F11: return 0x57; case SDL_SCANCODE_F12: return 0x58;
    case SDL_SCANCODE_KP_ENTER: return 0x11C; case SDL_SCANCODE_RCTRL: return 0x11D;
    case SDL_SCANCODE_KP_DIVIDE: return 0x135; case SDL_SCANCODE_RALT: return 0x138;
    case SDL_SCANCODE_HOME: return 0x147; case SDL_SCANCODE_UP: return 0x148; case SDL_SCANCODE_PAGEUP: return 0x149;
    case SDL_SCANCODE_LEFT: return 0x14B; case SDL_SCANCODE_RIGHT: return 0x14D;
    case SDL_SCANCODE_END: return 0x14F; case SDL_SCANCODE_DOWN: return 0x150; case SDL_SCANCODE_PAGEDOWN: return 0x151;
    case SDL_SCANCODE_INSERT: return 0x152; case SDL_SCANCODE_DELETE: return 0x153;
    default: return 0;
    }
}

static void kb_key(SDL_Scancode s, int down)
{
    uint16_t code = set1_code(s);
    if (!code) return;
    if (code & 0x100) kb_byte(0xE0);
    kb_byte((uint8_t)(code | (down ? 0 : 0x80)));
}

/* int 33h, called from the BIOS emulation */
int mouse_int33(CONTEXT *c)
{
    switch (AX(c)) {
    case 0x0000: /* reset: installed, 3 buttons */
    case 0x0021:
        set_ax(c, 0xFFFF);
        set_bx(c, 3);
        mouse_handler = 0;
        return 1;
    case 0x0003: { /* position and buttons */
        set_bx(c, (uint16_t)mouse_buttons);
        set_cx(c, (uint16_t)D32(LBD_MMOUSE_X));
        set_dx(c, (uint16_t)D32(LBD_MMOUSE_Y));
        return 1;
    }
    case 0x000C: /* event handler ES:EDX for events in CX */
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
    /* the handler takes the motion as the change of SI/DI from the last event */
    D16(MOUSE_PREV_MICKEY_X) = 0;
    D16(MOUSE_PREV_MICKEY_Y) = 0;
    irq_invoke_regs((void *)(uintptr_t)mouse_handler, mask, (uint32_t)mouse_buttons,
                    D32(LBD_MMOUSE_X), D32(LBD_MMOUSE_Y), (uint32_t)(int16_t)dx_mickeys, (uint32_t)(int16_t)dy_mickeys);
}

static void mouse_move_to(float wx, float wy)
{
    if (!texture) return;
    float lx, ly;
    SDL_RenderCoordinatesFromWindow(renderer, wx, wy, &lx, &ly);
    int tx = (int)lx, ty = (int)(ly * tex_h / logical_h(tex_h));
    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    if (tx >= tex_w) tx = tex_w - 1;
    if (ty >= tex_h) ty = tex_h - 1;
    /* game resolution may differ from the physical screen */
    int gw = (int)D32(LBD_GFX_W), gh = (int)D32(LBD_GFX_H);
    if (gw > 0 && gh > 0 && (gw != tex_w || gh != tex_h)) {
        tx = tx * gw / tex_w;
        ty = ty * gh / tex_h;
    }
    int cx = (int)D32(LBD_MMOUSE_X), cy = (int)D32(LBD_MMOUSE_Y);
    if (D32(MOUSE_PENDING)) {
        cx += (int)D32(MOUSE_PENDING_X);
        cy += (int)D32(MOUSE_PENDING_Y);
    }
    int rx = (int)D32(MOUSE_RATIO_X), ry = (int)D32(MOUSE_RATIO_Y);
    if (rx <= 0) rx = 1;
    if (ry <= 0) ry = 1;
    int dx = (tx - cx) * rx, dy = (ty - cy) * ry;
    if (dx || dy) mouse_send(1, dx, dy);
}

static void mouse_button(int sdl_button, int down)
{
    int bit;
    switch (sdl_button) {
    case SDL_BUTTON_LEFT: bit = 0; break;
    case SDL_BUTTON_RIGHT: bit = 1; break;
    case SDL_BUTTON_MIDDLE: bit = 2; break;
    default: return;
    }
    if (down) mouse_buttons |= 1 << bit; else mouse_buttons &= ~(1 << bit);
    mouse_send(down ? 2u << (bit * 2) : 4u << (bit * 2), 0, 0);
}

static void toggle_fullscreen(void)
{
    SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
}

/* Called from game context only (never from the exception handler), since
 * delivering input runs the game's interrupt handlers. */
static void pump(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
            gw_log("window closed");
            gw_exit(0);
            break;
        case SDL_EVENT_KEY_DOWN:
            if (ev.key.scancode == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT)) {
                if (!ev.key.repeat) toggle_fullscreen();
                break;
            }
            kb_key(ev.key.scancode, 1);
            break;
        case SDL_EVENT_KEY_UP:
            kb_key(ev.key.scancode, 0);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            mouse_move_to(ev.motion.x, ev.motion.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            mouse_move_to(ev.button.x, ev.button.y);
            mouse_button(ev.button.button, ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            break;
        }
    }
}

/* ------------------------------------------------------------ the window */

static int video_open(int w, int h)
{
    if (!window) {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            gw_fatal("SDL_Init failed: %s", SDL_GetError());
            return 0;
        }
        /* largest integer scale that fits comfortably on the desktop */
        int scale = 1;
        const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        if (dm) {
            int lh = logical_h(h);
            while (w * (scale + 1) <= dm->w * 9 / 10 && lh * (scale + 1) <= dm->h * 9 / 10) scale++;
        }
        window = SDL_CreateWindow("Gene Wars", w * scale, logical_h(h) * scale, SDL_WINDOW_RESIZABLE);
        if (!window) {
            gw_fatal("SDL_CreateWindow failed: %s", SDL_GetError());
            return 0;
        }
        renderer = SDL_CreateRenderer(window, NULL);
        if (!renderer) {
            gw_fatal("SDL_CreateRenderer failed: %s", SDL_GetError());
            return 0;
        }
        SDL_HideCursor();
        gw_log("video: SDL %d.%d.%d, renderer %s, window %dx%d", SDL_MAJOR_VERSION, SDL_MINOR_VERSION,
               SDL_MICRO_VERSION, SDL_GetRendererName(renderer), w * scale, logical_h(h) * scale);
    }
    if (!physical) physical = calloc(1, MAX_W * MAX_H);
    return 1;
}

/* ------------------------------------------------- replacements (hooks) */

/* LbScreenFindVideoModes: the 8-bit modes VGA/VESA would offer */
static uint32_t lb_find_video_modes(void)
{
    for (int m = 1; m < MODE_COUNT; m++)
        if (MI_W(m) && MI_BPP(m) == 8 && MI_VMODE(m) && MI_W(m) <= MAX_W && MI_H(m) <= MAX_H)
            MI_AVAIL(m) = 1;
    return 1;
}

/* LbScreenSetupAnyMode(mode, width, height, palette) - cdecl */
static uint32_t lb_screen_setup_any_mode(int mode, uint32_t width, uint32_t height, uint8_t *palette)
{
    mode = (int8_t)mode;
    if (!D32(MODES_SCANNED)) {
        D32(MODES_SCANNED) = 1;
        lb_find_video_modes();
    }
    if (mode <= 0 || mode >= MODE_COUNT || !MI_AVAIL(mode)) {
        gw_log("video: mode %d not available", mode);
        return (uint32_t)-1;
    }
    GAME_CALL(FN_MOUSE_SUSPEND, 0, 0, 0, 0);
    int pw = MI_W(mode), ph = MI_H(mode);
    gw_log("video: mode %d (%dx%d), graphics %ux%u", mode, pw, ph, width, height);
    if (!video_open(pw, ph)) return (uint32_t)-1;
    if (window) {
        int lh = logical_h(ph), ww, wh;
        SDL_GetWindowSize(window, &ww, &wh);
        if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) && (ww < pw || wh < lh))
            SDL_SetWindowSize(window, pw, lh);
    }
    memset(physical, 0, MAX_W * MAX_H);

    D16(LBD_OLD_MODE) = 3;
    D8(LBD_VESA_SETUP) = 0;                 /* linear copy in LbScreenSwap variants */
    D32(LBD_PHYS_SCREEN) = (uint32_t)(uintptr_t)physical;
    D16(LBD_DRAW_FLAGS) = 0;
    D32(LBD_PHYS_W) = pw;
    D8(LBD_DRAW_COLOUR) = 0;
    D32(LBD_PHYS_H) = ph;
    D32(LBD_GFX_W) = width;
    D32(LBD_GFX_H) = height;
    D16(LBD_SCREEN_MODE) = (uint16_t)mode;
    GAME_CALL(FN_SET_GRAPHICS_WINDOW, 0, 0, pw, ph);
    GAME_CALL(FN_3D_WINDOW, 0, 0, pw, ph);
    if (palette) {
        memcpy(dac, palette, 768);
        for (int i = 0; i < 256; i++) dac_to_pal32(i);
    }
    D32(SCREEN_INITIALISED) = 1;
    present();
    return 1;
}

/* LbScreenSwap: work screen -> physical screen -> window */
static uint32_t lb_screen_swap(void)
{
    GAME_CALL(FN_MOUSE_PLACE, 0, 0, 0, 0);
    uint32_t n = D32(LBD_GFX_W) * D32(LBD_GFX_H);
    if (physical && n <= MAX_W * MAX_H)
        memcpy(physical, (void *)(uintptr_t)D32(LBD_WSCREEN), n);
    GAME_CALL(FN_MOUSE_REMOVE, 0, 0, 0, 0);
    present();
    pump();
    return 1;
}

/* LbScreenWaitVbi: wait for the next 70 Hz retrace */
static uint32_t lb_screen_wait_vbi(void)
{
    static uint64_t next;
    const uint64_t period = 1000000000ull / 70;
    if (palette_dirty) present();
    pump();
    uint64_t now = SDL_GetTicksNS();
    if (next < now || next > now + period) next = now;
    next += period;
    while ((now = SDL_GetTicksNS()) < next) {
        uint64_t left = next - now;
        if (left > 2000000) SDL_DelayNS(left - 1000000);
    }
    return 1;
}

/* LbPaletteSet(palette) - cdecl */
static uint32_t lb_palette_set(uint8_t *palette)
{
    memcpy(dac, palette, 768);
    for (int i = 0; i < 256; i++) dac_to_pal32(i);
    present();
    pump();
    return 1;
}

/* entry points for the thunks in hookthunk.S */
uint32_t vid_find_video_modes(void) { return lb_find_video_modes(); }
uint32_t vid_screen_swap(void) { return lb_screen_swap(); }
uint32_t vid_screen_wait_vbi(void) { return lb_screen_wait_vbi(); }
uint32_t vid_screen_setup_any_mode(int mode, uint32_t w, uint32_t h, uint8_t *pal)
{
    return lb_screen_setup_any_mode(mode, w, h, pal);
}
uint32_t vid_palette_set(uint8_t *pal) { return lb_palette_set(pal); }

void video_hooks_install(void)
{
    extern char wct_vid_find_video_modes[], wct_vid_screen_swap[], wct_vid_screen_wait_vbi[];
    extern char wcs_vid_screen_setup_any_mode[], wcs_vid_palette_set[];
    static const uint8_t setup[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x38};
    static const uint8_t findm[] = {0x51, 0x52, 0xe8, 0x39, 0x3b, 0x00};
    static const uint8_t swap[] = {0x53, 0x51, 0x52, 0x56, 0x57, 0x83, 0xec, 0x04};
    static const uint8_t vbi[] = {0x52, 0xba, 0xda, 0x03, 0x00, 0x00};
    static const uint8_t pal[] = {0x53, 0x51, 0x52, 0x56, 0x8b, 0x5c, 0x24, 0x14};
    hook_jump(0x8fd40, wcs_vid_screen_setup_any_mode, setup, sizeof(setup));
    hook_jump(0x8ff90, wct_vid_find_video_modes, findm, sizeof(findm));
    hook_jump(0x8ffe0, wct_vid_screen_swap, swap, sizeof(swap));
    hook_jump(0x907f8, wct_vid_screen_wait_vbi, vbi, sizeof(vbi));
    hook_jump(0x9deac, wcs_vid_palette_set, pal, sizeof(pal));
}
