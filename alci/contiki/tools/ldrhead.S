// The start of every program loaded by the desktop (loader-elks.c, ldr.S):
// at 0 the entry from the desktop, then the way out to it.
        .arch   i8086, nojumps
        .code16
        .section .text.ldrhead, "ax"
        .global ldr_mod_tramp, ldr_mod_out
ldr_mod_tramp:
        call    *%ax                    // the function the desktop called
        ljmp    *ldr_core_back
ldr_mod_out:
        pop     %cx                     // the program's return address
        mov     ldr_tsp, %bx
        mov     %cx, (%bx)
        mov     %cs, 2(%bx)
        add     $4, %bx
        mov     %bx, ldr_tsp
        ljmp    *ldr_core_out
