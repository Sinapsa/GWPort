/* Calling Watcom register-convention code from C.
 *
 *   uint32_t wc_call(void *fn, uint32_t eax, uint32_t edx, uint32_t ebx, uint32_t ecx);
 *
 * Watcom passes the first four arguments in EAX, EDX, EBX, ECX and returns in EAX.
 * We save every register GCC expects preserved (plus EBP, which game code may use freely). */
        .text
        .globl  _wc_call
_wc_call:
        push    %ebp
        push    %ebx
        push    %esi
        push    %edi
        mov     20(%esp), %esi      /* fn  */
        mov     24(%esp), %eax
        mov     28(%esp), %edx
        mov     32(%esp), %ebx
        mov     36(%esp), %ecx
        cld
        call    *%esi
        pop     %edi
        pop     %esi
        pop     %ebx
        pop     %ebp
        ret

/* uint32_t wc_call5(void *fn, eax, edx, ebx, ecx, uint32_t stack1);
 * As wc_call with a fifth argument on the stack; the Watcom callee pops it
 * (ret $4). */
        .globl  _wc_call5
_wc_call5:
        push    %ebp
        push    %ebx
        push    %esi
        push    %edi
        mov     20(%esp), %esi      /* fn  */
        mov     24(%esp), %eax
        mov     28(%esp), %edx
        mov     32(%esp), %ebx
        mov     36(%esp), %ecx
        pushl   40(%esp)
        cld
        call    *%esi
        pop     %edi
        pop     %esi
        pop     %ebx
        pop     %ebp
        ret

/* uint32_t wc_call6(void *fn, eax, edx, ebx, ecx, uint32_t stack1, uint32_t stack2);
 * As wc_call5 with two stack arguments (stack1 nearest the return address);
 * the Watcom callee pops them (ret $8). */
        .globl  _wc_call6
_wc_call6:
        push    %ebp
        push    %ebx
        push    %esi
        push    %edi
        mov     20(%esp), %esi      /* fn  */
        mov     24(%esp), %eax
        mov     28(%esp), %edx
        mov     32(%esp), %ebx
        mov     36(%esp), %ecx
        pushl   44(%esp)            /* stack2 */
        pushl   44(%esp)            /* stack1 */
        cld
        call    *%esi
        pop     %edi
        pop     %esi
        pop     %ebx
        pop     %ebp
        ret
