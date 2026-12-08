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
