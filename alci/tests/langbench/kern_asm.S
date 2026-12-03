// langbench: the three kernels written by hand in 8086 assembly, with the
// same results as kern.c (the checksums must match). Calls as gcc-ia16's
// small model: arguments on the stack as words, SI, DI, BP, DS and ES kept.

        .arch   i8086, nojumps
        .code16

STRIDE  = 90
WC      = 62
FH      = 12

        .text

// ---------------------------------------------------------------------------
// K1: void k1_cell(c, fg, cx, cy): a text cell, CGA 640x200 two colours.
// The eight pixel rows unrolled, the row offsets as constants.

        .macro  INKROW r, off
        lodsb                           // the glyph row
        mov     rowbg+\r, %ah
        neg     %ah                     // the background: 0 or ff
        or      %ah, %al
        not     %al
        mov     %al, %es:\off(%di)
        .endm

        .macro  PAPROW r, off
        lodsb
        not     %al
        mov     rowbg+\r, %ah
        neg     %ah
        and     %ah, %al
        not     %al
        mov     %al, %es:\off(%di)
        .endm

        .macro  SPROW r, off
        mov     rowbg+\r, %al
        neg     %al
        not     %al
        mov     %al, %es:\off(%di)
        .endm

        .global k1_cell
k1_cell:
        push    %bp
        mov     %sp, %bp
        push    %si
        push    %di
        push    %es
        mov     10(%bp), %al            // (cy - 1) * 320 + cx
        dec     %al
        mov     %al, %ah
        xor     %al, %al                // * 256
        mov     %ax, %di
        shr     $1, %ax
        shr     $1, %ax                 // * 64
        add     %ax, %di
        mov     8(%bp), %al
        xor     %ah, %ah
        add     %ax, %di
        mov     $0xb800, %ax
        mov     %ax, %es
        mov     4(%bp), %bl
        cmp     $' ', %bl
        je      3f
        mov     %bl, %al
        sub     $32, %al
        cmp     $95, %al
        jbe     1f
        mov     $'?', %bl
1:      xor     %bh, %bh
        mov     $3, %cl
        shl     %cl, %bx
        lea     font8(%bx), %si
        cld
        cmpb    $1, 6(%bp)
        jne     2f
        INKROW  0, 0
        INKROW  1, 0x2000
        INKROW  2, 80
        INKROW  3, 0x2050
        INKROW  4, 160
        INKROW  5, 0x20a0
        INKROW  6, 240
        INKROW  7, 0x20f0
        jmp     9f
2:      PAPROW  0, 0
        PAPROW  1, 0x2000
        PAPROW  2, 80
        PAPROW  3, 0x2050
        PAPROW  4, 160
        PAPROW  5, 0x20a0
        PAPROW  6, 240
        PAPROW  7, 0x20f0
        jmp     9f
3:      SPROW   0, 0
        SPROW   1, 0x2000
        SPROW   2, 80
        SPROW   3, 0x2050
        SPROW   4, 160
        SPROW   5, 0x20a0
        SPROW   6, 240
        SPROW   7, 0x20f0
9:      pop     %es
        pop     %di
        pop     %si
        pop     %bp
        ret

// ---------------------------------------------------------------------------
// K2: void k2_glyph(x, y, c): a proportional letter ORed into the canvas.
// As Alci Write's fast path: each source byte read as a word at the
// letter's bit offset (o & 7), moved to the canvas's (x & 7), ORed in.
// The caller keeps the letter whole inside the row.

        .global k2_glyph
k2_glyph:
        push    %bp
        mov     %sp, %bp
        push    %si
        push    %di
        push    %es
        push    %ds
        mov     8(%bp), %bl             // c
        xor     %bh, %bh
        shl     $1, %bx
        mov     offs-64(%bx), %ax       // o
        mov     offs-62(%bx), %dx
        sub     %ax, %dx                // w (1 to 15 here)
        jz      9f
        mov     %ax, %si
        mov     %al, %cl
        and     $7, %cl                 // cl: o & 7
        shr     $1, %si
        shr     $1, %si
        shr     $1, %si
        add     strip, %si              // the source byte
        mov     4(%bp), %ax             // x
        mov     %al, %ch
        and     $7, %ch                 // ch: x & 7
        shr     $1, %ax
        shr     $1, %ax
        shr     $1, %ax
        add     bm, %ax
        mov     6(%bp), %bx             // y * 62 = y * 64 - y * 2
        mov     %bx, %di
        shl     $1, %bx
        neg     %bx
        push    %cx
        mov     $6, %cl
        shl     %cl, %di
        pop     %cx
        add     %bx, %di
        add     %ax, %di                // the canvas byte
        mov     %dl, %al                // nb = (w + 7) / 8; lm for the last byte
        add     $7, %al
        shr     $1, %al
        shr     $1, %al
        shr     $1, %al
        mov     %al, %dh                // dh: nb
        dec     %al
        shl     $1, %al
        shl     $1, %al
        shl     $1, %al
        sub     %al, %dl                // bits in the last byte, 1 to 8
        push    %cx
        mov     $8, %cl
        sub     %dl, %cl
        mov     $0xff, %bh
        shl     %cl, %bh                // bh: lm
        pop     %cx
        mov     %dh, %al
        xor     %ah, %ah
        mov     %ax, %bp                // bp: nb, to step back at each row
        mov     $FH, %dl                // dl: rows left
        mov     strip+2, %ax
        mov     bm+2, %es
        mov     %ax, %ds
        cld
1:      mov     %dh, %bl                // bytes left in the row
2:      lodsw
        dec     %si
        xchg    %al, %ah
        shl     %cl, %ax
        cmp     $1, %bl
        jne     3f
        and     %bh, %ah
3:      test    %ah, %ah
        jz      4f
        xor     %al, %al
        xchg    %cl, %ch
        shr     %cl, %ax
        xchg    %cl, %ch
        or      %ah, %es:(%di)
        or      %al, %es:1(%di)
4:      inc     %di
        dec     %bl
        jnz     2b
        sub     %bp, %si
        add     $STRIDE, %si
        sub     %bp, %di
        add     $WC, %di
        dec     %dl
        jnz     1b
9:      pop     %ds
        pop     %es
        pop     %di
        pop     %si
        pop     %bp
        ret

// ---------------------------------------------------------------------------
// K3: void z80_run(n): the Z80 interpreter. The Z80 registers live in the
// 8086's: A al, F ah, BC cx, DE dx, HL bp, PC si (a pointer into zm), the
// count in di; bx for the dispatch and the addresses. One jump table of 256
// handlers, each ending with the dispatch of the next opcode (no loop).
// LAHF gives S, Z and C in the Z80's places: masked to the flags kept.

        .macro  NEXT out=zd1
        dec     %di
        jz      \out
        mov     (%si), %bl
        inc     %si
        xor     %bh, %bh
        shl     $1, %bx
        jmp     *ztab(%bx)
        .endm

        .global z80_run
z80_run:
        push    %bp
        mov     %sp, %bp
        push    %si
        push    %di
        mov     4(%bp), %di
        mov     z+8, %si                // pc
        add     $zm, %si
        mov     z, %ax                  // a, f
        mov     z+2, %cx
        mov     z+4, %dx
        mov     z+6, %bp
        inc     %di
        NEXT    zd1

op01:   mov     (%si), %cx              // LD BC,nn
        add     $2, %si
        NEXT    zd1
op11:   mov     (%si), %dx              // LD DE,nn
        add     $2, %si
        NEXT    zd1
op21:   mov     (%si), %bp              // LD HL,nn
        add     $2, %si
        NEXT    zd1
op7e:   mov     %bp, %bx                // LD A,(HL)
        and     $0x3ff, %bx
        mov     zm(%bx), %al
        NEXT    zd1
zd1:   jmp     zdone
op81:   add     %cl, %al                // ADD A,C
        lahf
        and     $0xc1, %ah
        NEXT    zd2
op12:   mov     %dx, %bx                // LD (DE),A
        and     $0x3ff, %bx
        mov     %al, zm(%bx)
        NEXT    zd2
op23:   inc     %bp                     // INC HL
        NEXT    zd2
op13:   inc     %dx                     // INC DE
        NEXT    zd2
zd2:   jmp     zdone
op0b:   dec     %cx                     // DEC BC
        NEXT    zd3
op78:   mov     %ch, %al                // LD A,B
        NEXT    zd3
opb1:   or      %cl, %al                // OR C
        lahf
        and     $0xc0, %ah
        NEXT    zd3
op20:   test    $0x40, %ah              // JR NZ,e
        jnz     1f
        xchg    %ax, %bx
        mov     (%si), %al
        cbw
        xchg    %ax, %bx
        add     %bx, %si
1:      inc     %si
        NEXT    zd3
zd3:   jmp     zdone
opc3:   mov     (%si), %si              // JP nn
        add     $zm, %si
opnop:  NEXT    zd3

zdone:  sub     $zm, %si
        mov     %si, z+8
        mov     %ax, z
        mov     %cx, z+2
        mov     %dx, z+4
        mov     %bp, z+6
        pop     %di
        pop     %si
        pop     %bp
        ret

        .data
        .p2align 1
ztab:
        .set    i, 0
        .rept   256
        .if     i == 0x01
        .word   op01
        .elseif i == 0x11
        .word   op11
        .elseif i == 0x21
        .word   op21
        .elseif i == 0x7e
        .word   op7e
        .elseif i == 0x81
        .word   op81
        .elseif i == 0x12
        .word   op12
        .elseif i == 0x23
        .word   op23
        .elseif i == 0x13
        .word   op13
        .elseif i == 0x0b
        .word   op0b
        .elseif i == 0x78
        .word   op78
        .elseif i == 0x20
        .word   op20
        .elseif i == 0xb1
        .word   opb1
        .elseif i == 0xc3
        .word   opc3
        .else
        .word   opnop
        .endif
        .set    i, i + 1
        .endr
