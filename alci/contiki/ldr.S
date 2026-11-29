// ldr.S: the desktop's side of the calls between the desktop and the
// programs it loads (loader-elks.c). A program's code is in a segment of
// its own and returns with a near ret, the desktop's code likewise; the
// return address of the other side is kept on a small stack of its own
// (ldr_tstack) so that the called function finds its arguments where it
// expects them.

        .arch   i8086, nojumps
        .code16
        .text

// slot i: a near address in the desktop that calls the program function
// in ldr_slottab[i] (offset, segment); given to CTK and EK in place of the
// program's own function pointers
        .global ldr_slots
ldr_slots:
        .set    i, 0
        .rept   48
        .byte   0xbb                    // mov $i*4, %bx
        .word   i*4
        .byte   0xe9                    // jmp ldr_call_in
        .word   ldr_call_in - (. + 2)
        .set    i, i + 1
        .endr

ldr_call_in:
        mov     ldr_slottab(%bx), %ax
        mov     ldr_slottab+2(%bx), %dx
        pop     %cx                     // the desktop's return address
        mov     ldr_tsp, %bx
        mov     %cx, (%bx)
        add     $4, %bx
        mov     %bx, ldr_tsp
        push    %dx                     // the program's trampoline, at 0
        xor     %cx, %cx
        push    %cx
        lret

// the program's function returned: back to the desktop code that called it
        .global ldr_back
ldr_back:
        mov     ldr_tsp, %bx
        sub     $4, %bx
        mov     %bx, ldr_tsp
        jmp     *(%bx)

// a program calls a desktop function (in %ax); its return address and
// code segment are on ldr_tstack
        .global ldr_out
ldr_out:
        call    *%ax
        mov     ldr_tsp, %bx
        sub     $4, %bx
        mov     %bx, ldr_tsp
        push    2(%bx)
        push    (%bx)
        lret
