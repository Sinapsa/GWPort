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

/*   void irq_invoke_regs(void *handler, eax, ebx, ecx, edx, esi, edi);
 * Interrupt-style call with general registers loaded (int 33h event handler). */
        .globl  _irq_invoke_regs
_irq_invoke_regs:
        push    %ebp
        push    %ebx
        push    %esi
        push    %edi
        mov     20(%esp), %eax
        mov     %eax, irq_target
        mov     24(%esp), %eax
        mov     28(%esp), %ebx
        mov     32(%esp), %ecx
        mov     36(%esp), %edx
        mov     40(%esp), %esi
        mov     44(%esp), %edi
        pushfl
        push    %cs
        call    *irq_target
        cld
        pop     %edi
        pop     %esi
        pop     %ebx
        pop     %ebp
        ret

        .data
irq_target:
        .long   0
        .text

/* Default "previous handler" for vectors the game chains to. */
        .globl  _iret_stub
_iret_stub:
        iret
