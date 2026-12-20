/* BIOS interrupts and hardware ports. First pass: log what the game asks for
 * so we know which devices need real emulation. */
#include "trap.h"

int bios_int(int num, CONTEXT *c)
{
    switch (num) {
    case 0x10:
        if (AH(c) == 0x4F) {
            extern int g_s_exe_mode;
            int s_vbe(CONTEXT *r, uint8_t *rmi);
            if (g_s_exe_mode && s_vbe(c, NULL)) return 1;   /* S.EXE (s_exe.c) */
        }
        gw_log("int 10h ax=%04x bx=%04x", AX(c), BX(c));
        if (AH(c) == 0x4F) {          /* VESA: report unsupported for now */
            set_ax(c, 0x014F);
            return 1;
        }
        return 1;
    case 0x16: { /* keyboard BIOS (video.c) */
        extern int keyboard_int16(CONTEXT *c);
        return keyboard_int16(c);
    }
    case 0x33: { /* mouse driver (video.c) */
        extern int mouse_int33(CONTEXT *c);
        return mouse_int33(c);
    }
    case 0x2F:
        gw_log("int 2Fh ax=%04x", AX(c));
        return 1;
    }
    return 0;
}

int port_in(uint16_t port, int size, uint32_t *value)
{
    static int logged[0x10000 / 32];
    extern int video_port_in(uint16_t port, uint32_t *value);
    extern int input_port_in(uint16_t port, uint32_t *value);
    *value = 0;
    if (video_port_in(port, value) || input_port_in(port, value))
        return 1;
    if (port == 0x3DA) {               /* VGA input status: toggle retrace bits */
        extern int g_s_exe_mode;
        if (g_s_exe_mode) { void s_present(int force); s_present(0); }
        static uint8_t t;
        t ^= 0x09;
        *value = t;
        return 1;
    }
    if (!(logged[port / 32] & (1 << (port % 32)))) {
        logged[port / 32] |= 1 << (port % 32);
        gw_log("in port %04x (size %d)", port, size);
    }
    return 1;
}

int port_out(uint16_t port, int size, uint32_t value)
{
    extern void pit_write(uint16_t port, uint8_t v);
    extern int video_port_out(uint16_t port, uint32_t value);
    if (video_port_out(port, value))
        return 1;
    if (port == 0x61)                   /* keyboard acknowledge / speaker gate */
        return 1;
    if (port == 0x40 || port == 0x43) {
        pit_write(port, (uint8_t)value);
        return 1;
    }
    if (port == 0x20 || port == 0xA0)   /* PIC end-of-interrupt */
        return 1;
    static int logged[0x10000 / 32];
    if (!(logged[port / 32] & (1 << (port % 32)))) {
        logged[port / 32] |= 1 << (port % 32);
        gw_log("out port %04x <- %x (size %d)", port, value, size);
    }
    return 1;
}
