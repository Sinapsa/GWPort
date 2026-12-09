/* Thunks letting game code call C replacement functions.
 *
 * Watcom passes the first four arguments in EAX, EDX, EBX, ECX, returns in
 * EAX and expects every other register preserved. GCC's cdecl expects
 * arguments on the stack and may clobber ECX and EDX. Each thunk saves ECX and
 * EDX, pushes the register arguments for C and calls the replacement.
 *
 * WC_THUNK name, nargs  defines _wct_<name>, which calls C function <name>.
 * Only register arguments are supported (functions with at most 4 arguments). */
        .macro WC_THUNK name, nargs
        .globl  _wct_\name
_wct_\name:
        push    %ecx
        push    %edx
        .if \nargs >= 4
        push    %ecx
        .endif
        .if \nargs >= 3
        push    %ebx
        .endif
        .if \nargs >= 2
        push    %edx
        .endif
        .if \nargs >= 1
        push    %eax
        .endif
        cld
        call    _\name
        add     $(4 * \nargs), %esp
        pop     %edx
        pop     %ecx
        ret
        .endm

        .text
        /* CD audio (replaces the sound library's cd_ctrl module) */
        WC_THUNK cd_hook_init, 0
        WC_THUNK cd_hook_play, 3
        WC_THUNK cd_hook_stop, 1
        WC_THUNK cd_hook_resume, 1
        WC_THUNK cd_hook_set_volume, 1
        WC_THUNK cd_hook_get_volume, 0
        WC_THUNK cd_hook_mscdex_version, 0

/* CDECL_THUNK name, nargs  defines _wcs_<name> for game functions that take
 * their arguments on the stack (Watcom __cdecl): copies the arguments and
 * preserves ECX/EDX as well, which the original functions did. */
        .macro CDECL_THUNK name, nargs
        .globl  _wcs_\name
_wcs_\name:
        push    %ecx
        push    %edx
        .rept \nargs
        pushl   (12 + 4 * (\nargs - 1))(%esp)
        .endr
        cld
        call    _\name
        add     $(4 * \nargs), %esp
        pop     %edx
        pop     %ecx
        ret
        .endm

        /* EngineRewrite bflibrary x86-win-sdl: screen and palette */
        WC_THUNK LbScreenFindVideoModes, 0
        WC_THUNK LbScreenSwap, 0
        WC_THUNK LbScreenWaitVbi, 0
        CDECL_THUNK vid_screen_setup, 4
        CDECL_THUNK LbPaletteSet, 1

        /* VGA window emulation (vga.c) */
        WC_THUNK vid_vesa_set_page, 1
        WC_THUNK vid_interface_switch, 0
        WC_THUNK vid_options_hit, 1
        WC_THUNK vid_blit0, 4
        WC_THUNK vid_blit1, 4
        WC_THUNK vid_blit2, 4
        WC_THUNK vid_blit3, 4
        WC_THUNK vid_blit4, 4

        /* setup_vecs (0xd8963): four register arguments plus the window
         * height on the stack, `ret 4`, preserves every register. */
        .globl  _wct_vid_setup_vecs
_wct_vid_setup_vecs:
        push    %eax
        push    %ecx
        push    %edx
        pushl   12(%esp)                /* caller's return address */
        pushl   20(%esp)                /* window_height */
        push    %ecx
        push    %ebx
        push    %edx
        push    %eax
        cld
        call    _vid_setup_vecs
        add     $24, %esp
        pop     %edx
        pop     %ecx
        pop     %eax
        ret     $4

        /* memory pools (mem.c) */
        WC_THUNK mem_setup_pools, 0

        /* functions rewritten in EngineRewrite (er_hooks.c) */
        WC_THUNK er_DrawSingleColumn, 3
        WC_THUNK er_DrawRefreshColumns, 1
        WC_THUNK er_MapDraw, 1
        WC_THUNK er_FragCopy, 1
        WC_THUNK er_RefreshFromBScreen, 1
        WC_THUNK er_ScrollHandler, 1
        WC_THUNK er_DrawTopRow, 2
        WC_THUNK er_DrawBottomRow, 2
        WC_THUNK er_DrawLeftColumn, 2
        WC_THUNK er_DrawRightColumn, 2
        WC_THUNK er_RegisterPoint, 3
        WC_THUNK er_FillRefreshColumns, 3
        WC_THUNK er_RadarDot, 3

        /* movie options (movie.c) */
        WC_THUNK movie_play, 4
