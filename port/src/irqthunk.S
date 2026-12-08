/* Interrupt-style call into a game interrupt handler.
 *
 *   void irq_invoke(void *handler);
 *
 * Builds the frame the CPU would push for an interrupt (EFLAGS, CS, EIP) so the
 * handler's IRETD - or its far jump to the "old" handler, which is iret_stub -
 * returns here. */
        .text
        .globl  _irq_invoke
_irq_invoke:
        push    %ebp
        push    %ebx
        push    %esi
        push    %edi
        mov     20(%esp), %eax
        pushfl
        push    %cs
        call    *%eax
        cld
        pop     %edi
        pop     %esi
        pop     %ebx
        pop     %ebp
        ret

/* Default "previous handler" for vectors the game chains to. */
        .globl  _iret_stub
_iret_stub:
        iret
