; video.asm: TMS9918 video engine of the ColecoXT runtime (8086, NASM)
;
; A code segment of its own. The runtime far-calls offset 0 once per frame
; with DS = the Z80 space: VRAM at DS:2000h, VDP state in the runtime's
; scratch corner (vr_scr). Every register may be used; the caller saved them.
;
; A common core decodes the TMS9918 mode, works out from the log of VRAM
; ranges written which 8x8 cells changed, and handles sprites (at most four
; on a line, lower number in front). It hands each cell to the drawing
; module of the chosen display mode as 8 rows of (pattern, fg, bg), with
; transparent colours already replaced by the backdrop; Text and Multicolor
; screens are turned into the same form. Sprites go out one line at a time.
;
; Display modes (vr_mode, chosen at start):
;   0 CGA 320x200, 4 colours       1 CGA 640x200 monochrome (dithered)
;   2 CGA 160x100, 16 colours (text mode, half blocks)
;   3 EGA 320x200, 16 colours      4 VGA 320x200, 256 colours (exact)
;
; What the loader does before the first frame (the engine itself only
; writes video memory, plus the EGA registers it needs):
;   0  INT 10h AX=0004h; port 3D9h = palette byte (bit 5 palette 1, bit 4
;      bright, bits 0-3 background colour); vr_map = TMS -> 0-3
;   1  INT 10h AX=0006h; vr_map = TMS -> brightness level 0-4
;   2  INT 10h AX=0003h, then CRTC (3D4h/3D5h) R4=7Fh R5=06h R6=64h R7=70h
;      R9=01h and port 3D8h=09h (blinking off: 16 background colours);
;      vr_map = TMS -> CGA colour 0-15
;   3  INT 10h AX=000Dh; vr_map = TMS -> EGA colour 0-15
;   4  INT 10h AX=0013h; DAC entries 0-15 = the TMS9918 palette
; and fills vr_scr (the runtime corner), vr_ret (rt_render_back), vr_opts.

cpu 8086
bits 16
org 0

vr_entry:   jmp near vr_frame       ; offset 0: far call, once per frame
            nop
vr_mode:    db 4                    ; 4: display mode (above)
vr_opts:    db 0                    ; 5: bits 0-1: frames skipped between two drawn (0-3)
vr_scr:     dw 0x7E00               ; 6: runtime scratch address in DS
vr_map:     db 0,0,1,1,2,2,3,1,3,3,3,3,1,2,3,3  ; 8: TMS colour -> mode colour
vr_ret:     dd 0                    ; 18h: where to go back (the runtime's rt_render_back), set by the loader
st_full:    dw 0                    ; 1Ch: statistics: whole redraws (registers, too many ranges)...
st_all:     dw 0                    ; 1Eh: ...of which: too many ranges logged
st_cells:   dw 0                    ; 20h: cells drawn (wraps)
st_cellsh:  dw 0                    ; 22h
st_lines:   dw 0                    ; 24h: sprite lines drawn (wraps)
st_linesh:  dw 0                    ; 26h
vr_drawn:   db 0                    ; 28h: set to 1 when a frame is drawn (for test benches)

VRAM    equ 0x2000
S_REGS  equ 0x28                    ; offsets in the runtime scratch corner
S_LOG   equ 0x40
S_NLOG  equ 0x20
S_ALL   equ 0x1B
S_RUN   equ 0x1C
S_ADDR  equ 0x10

; cell %1 (a register) is to be drawn: flag it and put it on the list
%macro MARK 1
    cmp byte [cs:cdirty+%1], 0
    jne %%d
    mov byte [cs:cdirty+%1], 1
    push di
    mov di, [cs:dcount]
    mov [cs:dlist+di], %1
    add word [cs:dcount], 2
    pop di
    mov byte [cs:v_anycell], 1
%%d:
%endmacro

T_G1    equ 0
T_G2    equ 1
T_TEXT  equ 2
T_MULTI equ 3
T_BLANK equ 4

; Entered with a far JMP and left with one (stack-free, and test benches
; handle far jumps better than far calls)
; ======================================================================
vr_frame:
    cld
    mov al, [cs:vr_opts]
    and al, 3
    jz .draw
    inc byte [cs:v_skip]
    cmp [cs:v_skip], al
    ja .draw0
    jmp far [cs:vr_ret]             ; not this one: the VRAM log keeps building up
.draw0:
    mov byte [cs:v_skip], 0
.draw:
    mov byte [cs:vr_drawn], 1
    mov bx, [cs:vr_scr]
    mov [cs:v_scr], bx
    mov al, [cs:vr_mode]
    mov [cs:v_bmode], al
    call be_select                  ; ES = video memory, back-end vectors
    call vr_decode                  ; mode, table bases; v_full if registers changed
    mov al, [cs:v_back]
    mov ah, [cs:vr_mode]
    cmp ax, [cs:v_tabkey]
    je .tabok
    mov [cs:v_tabkey], ax
    call [cs:be_tables]             ; colour byte -> video words, for this backdrop
.tabok:
    call vr_ranges                  ; cells, patterns, sprites touched
    mov al, [cs:v_type]
    cmp al, T_BLANK
    jne .shown
    cmp byte [cs:v_full], 0
    je .done
    mov al, [cs:v_back]
    call [cs:be_clear]
    jmp .done
.shown:
    cmp byte [cs:v_full], 0
    je .part
    inc word [cs:st_full]
    mov al, [cs:v_back]
    call [cs:be_clear]
    call vr_all_dirty
    jmp .cells
.part:
    cmp al, T_TEXT
    jb .patmap
    ; Text, Multicolor: any change redraws the whole screen
    cmp byte [cs:v_any], 0
    je .done
    call vr_all_dirty
    jmp .cells
.patmap:
    call vr_pat_cells               ; changed patterns -> cells using them
.cells:
    cmp byte [cs:v_type], T_TEXT
    je .nospr
    call vr_spr_prepare             ; boxes: old and new sprite areas dirty
.nospr:
    call vr_draw_cells
    cmp byte [cs:v_type], T_TEXT
    je .done
    call vr_spr_draw
.done:
    mov byte [cs:v_full], 0
    mov byte [cs:v_any], 0
    jmp far [cs:vr_ret]

; ---- mode and table bases ---------------------------------------------
vr_decode:
    mov si, [cs:v_scr]
    add si, S_REGS
    mov di, v_last
    mov cx, 8
    xor dx, dx
.cmp:
    mov al, [si]
    cmp al, [cs:di]
    je .same
    mov [cs:di], al
    inc dx
.same:
    inc si
    inc di
    loop .cmp
    cmp byte [cs:v_started], 0
    jne .st
    mov byte [cs:v_started], 1
    inc dx
.st:
    test dx, dx
    jz .bases
    mov byte [cs:v_full], 1
.bases:
    mov al, [cs:v_last+7]
    and al, 15
    mov [cs:v_back], al
    mov al, [cs:v_last+7]
    mov cl, 4
    shr al, cl
    mov [cs:v_textfg], al
    ; type
    mov ah, [cs:v_last+1]
    mov byte [cs:v_type], T_BLANK
    test ah, 0x40
    jz .t
    mov byte [cs:v_type], T_TEXT
    test ah, 0x10
    jnz .t
    mov byte [cs:v_type], T_MULTI
    test ah, 0x08
    jnz .t
    mov byte [cs:v_type], T_G1
    test byte [cs:v_last+0], 2
    jz .t
    mov byte [cs:v_type], T_G2
.t:
    ; name table: R2 * 400h
    mov al, [cs:v_last+2]
    and ax, 15
    mov cl, 10
    shl ax, cl
    mov [cs:v_nt], ax
    ; pattern generator
    mov al, [cs:v_last+4]
    cmp byte [cs:v_type], T_G2
    jne .pg1
    and ax, 4
    mov cl, 11
    shl ax, cl
    mov [cs:v_pg], ax               ; 0 or 2000h
    mov al, [cs:v_last+3]
    and ax, 0x80
    mov cl, 6
    shl ax, cl
    mov [cs:v_ct], ax               ; 0 or 2000h
    ; masks: anything but the full tables is redrawn whole on writes
    mov byte [cs:v_g2full], 0
    mov al, [cs:v_last+4]
    and al, 3
    cmp al, 3
    jne .sp
    mov al, [cs:v_last+3]
    and al, 0x7F
    cmp al, 0x7F
    jne .sp
    mov byte [cs:v_g2full], 1
    jmp .sp
.pg1:
    and ax, 7
    mov cl, 11
    shl ax, cl
    mov [cs:v_pg], ax
    mov al, [cs:v_last+3]
    xor ah, ah
    mov cl, 6
    shl ax, cl
    mov [cs:v_ct], ax
.sp:
    mov al, [cs:v_last+5]
    and ax, 0x7F
    mov cl, 7
    shl ax, cl
    mov [cs:v_sat], ax
    mov al, [cs:v_last+6]
    and ax, 7
    mov cl, 11
    shl ax, cl
    mov [cs:v_spg], ax
    ret

; ---- VRAM ranges written since the last frame -------------------------
vr_ranges:
    mov si, [cs:v_scr]
    cmp byte [si+S_ALL], 0
    je .log
    inc word [cs:st_all]
    mov byte [cs:v_full], 1
    mov byte [cs:v_any], 1
    mov byte [cs:v_sprchg], 1
.log:
    xor cx, cx
    mov cl, [si+S_NLOG]
    lea di, [si+S_LOG]
    jcxz .open
.next:
    mov ax, [di]
    mov dx, [di+2]
    push cx
    push di
    call vr_range
    pop di
    pop cx
    add di, 4
    loop .next
.open:
    mov si, [cs:v_scr]
    mov ax, [si+S_RUN]
    mov dx, [si+S_ADDR]
    call vr_range                   ; the range still being written
    mov si, [cs:v_scr]
    mov ax, [si+S_ADDR]
    mov [si+S_RUN], ax
    mov word [si+S_NLOG], 0
    mov byte [si+S_ALL], 0
    ret

; one range [AX, DX): a wrapped one is two
vr_range:
    cmp ax, dx
    je .r
    jb vr_range1
    push dx
    mov dx, 0x4000
    call vr_range1
    pop dx
    xor ax, ax
    jmp vr_range1
.r: ret

; [AX, DX) with AX < DX: what it touches
vr_range1:
    mov byte [cs:v_any], 1
    mov [cs:r_lo], ax
    mov [cs:r_hi], dx
    ; sprite tables: attributes (128 bytes) and patterns (2 KB)
    mov bx, [cs:v_sat]
    mov cx, 128
    call r_meet
    jnc .s1
    mov byte [cs:v_sprchg], 1
.s1:
    mov bx, [cs:v_spg]
    mov cx, 0x800
    call r_meet
    jnc .s2
    mov byte [cs:v_sprchg], 1
.s2:
    mov al, [cs:v_type]
    cmp al, T_TEXT
    jae .ret                        ; Text, Multicolor, blank: any write redraws
    ; name table: the cells written
    mov bx, [cs:v_nt]
    mov cx, 768
    call r_meet
    jnc .pat
    ; AX..DX-1 = part inside, relative to the table
    ; only names that differ from what is on screen (BX = name table):
    ; a string compare runs over the equal ones
    mov si, ax
    add si, bx
    add si, VRAM
    mov di, ax
    add di, sh_name
    mov cx, dx
    sub cx, ax
    push es
    push cs
    pop es
.nc:
    jcxz .nd
    repe cmpsb
    je .nd                          ; equal to the end
    mov al, [si-1]
    mov [es:di-1], al
    push bx
    mov bx, di
    sub bx, sh_name+1
    MARK bx
    pop bx
    jmp .nc
.nd:
    pop es
.pat:
    cmp byte [cs:v_type], T_G2
    je .g2
    ; Graphics I: pattern table (256 x 8) and colour table (32 groups of 8)
    mov bx, [cs:v_pg]
    mov cx, 0x800
    call r_meet
    jnc .col1
    mov word [cs:m_src], 0          ; compare with the pattern shadow
    call mark_pats
.col1:
    mov bx, [cs:v_ct]
    mov cx, 32
    call r_meet
    jnc .ret
    ; colour groups AX..DX-1 that changed -> patterns group*8 .. +7
.cg:
    mov si, ax
    mov bx, [cs:v_ct]
    mov cl, [si+bx+VRAM]
    cmp cl, [cs:sh_ct+si]
    je .cn
    mov [cs:sh_ct+si], cl
    push ax
    push dx
    mov cl, 3
    shl ax, cl
    mov dx, ax
    add dx, 8
    call mark_idx
    pop dx
    pop ax
.cn:
    inc ax
    cmp ax, dx
    jb .cg
    ret
.g2:
    ; Graphics II: pattern and colour tables, 6 KB each, parallel
    mov bx, [cs:v_pg]
    mov cx, 0x1800
    call r_meet
    jnc .c2
    cmp byte [cs:v_g2full], 0
    je .whole
    mov word [cs:m_src], 0          ; pattern table
    call mark_pats
.c2:
    mov bx, [cs:v_ct]
    mov cx, 0x1800
    call r_meet
    jnc .ret
    cmp byte [cs:v_g2full], 0
    je .whole
    mov word [cs:m_src], 1          ; colour table (Graphics II)
    call mark_pats
.ret:
    ret
.whole:
    mov byte [cs:v_full], 1
    ret

; does [r_lo, r_hi) meet the table [BX, BX+CX)? CF=1 if so, with
; AX..DX = the common part, relative to BX
r_meet:
    mov ax, [cs:r_lo]
    mov dx, [cs:r_hi]
    add cx, bx                      ; table end
    cmp ax, cx
    jae .no
    cmp dx, bx
    jbe .no
    cmp ax, bx
    jae .a
    mov ax, bx
.a: cmp dx, cx
    jbe .d
    mov dx, cx
.d: sub ax, bx
    sub dx, bx
    stc
    ret
.no:
    clc
    ret

; bytes AX..DX-1 of a pattern/colour table: patterns AX/8 .. (DX-1)/8
; (only those whose 8 bytes differ from the shadow copy: m_src = 0 the
; pattern table, 1 the Graphics II colour table)
mark_pats:
    mov cl, 3
    shr ax, cl
    dec dx
    shr dx, cl
    inc dx
.p: push ax
    push dx
    mov cl, 3
    shl ax, cl                      ; byte offset in the table
    mov si, ax
    mov di, ax
    cmp word [cs:m_src], 0
    jne .ct
    add si, [cs:v_pg]
    add di, sh_pg
    jmp .cmp
.ct:
    add si, [cs:v_ct]
    add di, sh_ct
.cmp:
    add si, VRAM
    push es
    mov bx, cs
    mov es, bx
    mov cx, 4
    push si
    push di
    repe cmpsw
    pop di
    pop si
    je .same
    mov cx, 4
    rep movsw                       ; shadow = VRAM
    pop es
    pop dx
    pop ax
    push ax
    push dx
    mov dx, ax
    inc dx
    call mark_idx
    jmp .nx
.same:
    pop es
.nx:
    pop dx
    pop ax
    inc ax
    cmp ax, dx
    jb .p
    ret
mark_idx:                           ; pattern indices AX..DX-1
    mov byte [cs:v_anypat], 1
.l: mov si, ax
    mov byte [cs:pdirty+si], 1
    inc ax
    cmp ax, dx
    jb .l
    ret

vr_all_dirty:
    push es
    mov ax, cs
    mov es, ax
    mov byte [cs:v_allcells], 1     ; every cell, in order (the list is not needed)
    ; the shadows take the tables as they are now
    mov si, [cs:v_nt]
    add si, VRAM
    mov di, sh_name
    mov cx, 768/2
    rep movsw
    mov si, [cs:v_pg]
    add si, VRAM
    mov di, sh_pg
    mov cx, 0x1800/2
    rep movsw
    mov si, [cs:v_ct]
    add si, VRAM
    mov di, sh_ct
    mov cx, 0x1800/2
    rep movsw
    pop es
    mov byte [cs:v_anycell], 1
    mov byte [cs:v_sprchg], 1
    mov byte [cs:v_anypat], 0
    ret

; changed patterns: every cell showing one of them is dirty
vr_pat_cells:
    cmp byte [cs:v_anypat], 0
    je .r
    mov byte [cs:v_anypat], 0
    mov si, [cs:v_nt]
    add si, VRAM
    xor bx, bx                      ; cell number
    xor dx, dx                      ; third * 256 (Graphics II)
.l: mov al, [si+bx]
    xor ah, ah
    add ax, dx
    mov di, ax
    cmp byte [cs:pdirty+di], 0
    je .n
    MARK bx
.n: inc bx
    cmp byte [cs:v_type], T_G2
    jne .g1
    mov ax, bx
    and ax, 0xFF
    jnz .g1
    add dx, 256                     ; next third of the screen
.g1:
    cmp bx, 768
    jb .l
    ; clear the pattern marks
    push es
    mov ax, cs
    mov es, ax
    mov di, pdirty
    mov cx, 768/2
    xor ax, ax
    rep stosw
    pop es
.r: ret

; ---- cells ------------------------------------------------------------
vr_draw_cells:
    cmp byte [cs:v_anycell], 0
    je .r
    mov byte [cs:v_anycell], 0
    cmp byte [cs:v_allcells], 0
    je .list
    mov byte [cs:v_allcells], 0
    xor bx, bx
.a: mov byte [cs:cdirty+bx], 0
    push bx
    call draw_cell
    pop bx
    inc bx
    cmp bx, 768
    jb .a
    mov word [cs:dcount], 0
    ret
.list:
    xor si, si
.l: cmp si, [cs:dcount]
    jae .e
    mov bx, [cs:dlist+si]
    mov byte [cs:cdirty+bx], 0
    push si
    call draw_cell
    pop si
    add si, 2
    jmp .l
.e: mov word [cs:dcount], 0
.r: ret

; cell BX: its row and column, pointers, then the drawing module
draw_cell:
    mov ax, bx
    and al, 31
    mov [cs:c_col], al
    mov ax, bx
    mov cl, 5
    shr ax, cl
    mov [cs:c_row], al
    cmp byte [cs:v_type], T_G1
    jne .other
    ; Graphics I, the common case, inline
    mov si, [cs:v_nt]
    mov al, [si+bx+VRAM]
    xor ah, ah
    mov dx, ax
    mov cl, 3
    shl ax, cl
    add ax, [cs:v_pg]
    add ax, VRAM
    mov [cs:c_patp], ax
    shr dx, cl
    add dx, [cs:v_ct]
    add dx, VRAM
    mov [cs:c_colp], dx
    mov word [cs:c_colstep], 0
    jmp .draw
.other:
    cmp byte [cs:v_type], T_G2
    jne .slow
    cmp byte [cs:v_g2full], 0
    je .slow
    ; Graphics II with full tables: index = third * 256 + name
    mov si, [cs:v_nt]
    mov al, [si+bx+VRAM]
    mov ah, bh                      ; cell / 256 = third
    mov cl, 3
    shl ax, cl
    mov dx, ax
    add ax, [cs:v_pg]
    add ax, VRAM
    mov [cs:c_patp], ax
    add dx, [cs:v_ct]
    add dx, VRAM
    mov [cs:c_colp], dx
    mov word [cs:c_colstep], 1
    jmp .draw
.slow:
    call vr_build_cell
.draw:
    call [cs:be_cell]
    add word [cs:st_cells], 1
    adc word [cs:st_cellsh], 0
    ret

; the cell (c_col, c_row) for the drawing module: c_patp = its 8 pattern
; bytes, c_colp = its colour bytes (fg << 4 | bg), c_colstep = 0 when one
; colour byte serves the 8 rows (Graphics I), 1 when each row has its own.
; All three are DS offsets (VRAM, or a buffer in the runtime corner).
vr_build_cell:
    mov al, [cs:v_type]
    cmp al, T_TEXT
    jne .nt
    jmp build_text
.nt:
    cmp al, T_MULTI
    jne .gr
    jmp build_multi
.gr:
    mov al, [cs:c_row]
    mov ah, 32
    mul ah
    add al, [cs:c_col]
    adc ah, 0
    mov si, [cs:v_nt]
    add si, ax
    mov al, [si+VRAM]               ; the name
    xor ah, ah
    cmp byte [cs:v_type], T_G2
    je .g2
    ; Graphics I
    mov dx, ax
    mov cl, 3
    shl ax, cl
    add ax, [cs:v_pg]
    add ax, VRAM
    mov [cs:c_patp], ax
    shr dx, cl
    add dx, [cs:v_ct]
    add dx, VRAM
    mov [cs:c_colp], dx
    mov word [cs:c_colstep], 0
    ret
.g2:
    ; index = third * 256 + name, masked
    mov dl, [cs:c_row]
    mov cl, 3
    shr dl, cl
    mov ah, dl                      ; AX = index
    mov dx, ax
    mov bl, [cs:v_last+4]
    and bx, 3
    mov bh, bl
    mov bl, 0xFF                    ; pattern mask
    and ax, bx
    mov cl, 3
    shl ax, cl
    add ax, [cs:v_pg]
    add ax, VRAM
    mov [cs:c_patp], ax
    mov al, [cs:v_last+3]
    and ax, 0x7F
    shl ax, cl
    or al, 7                        ; colour mask
    and dx, ax
    shl dx, cl
    add dx, [cs:v_ct]
    add dx, VRAM
    mov [cs:c_colp], dx
    mov word [cs:c_colstep], 1
    ret

; Text and Multicolor cells are built in a buffer of the runtime corner
; (offset 1E0h: 8 pattern bytes, then 8 colour bytes)
cbuf_set:
    mov ax, [cs:v_scr]
    add ax, 0x1E0
    mov [cs:c_patp], ax
    add ax, 8
    mov [cs:c_colp], ax
    mov word [cs:c_colstep], 1
    mov di, [cs:v_scr]
    add di, 0x1E0                   ; DS:DI = the buffer
    ret

; Multicolor: two 4x4 blocks per row of the cell -> pattern F0h, the
; colour byte as it is (left block = fg, right = bg)
build_multi:
    call cbuf_set
    mov al, [cs:c_row]
    mov ah, 32
    mul ah
    add al, [cs:c_col]
    adc ah, 0
    mov si, [cs:v_nt]
    add si, ax
    mov al, [si+VRAM]
    xor ah, ah
    mov cl, 3
    shl ax, cl
    add ax, [cs:v_pg]
    mov si, ax
    mov al, [cs:c_row]
    and ax, 3
    shl al, 1
    add si, ax                      ; + (row & 3) * 2
    add si, VRAM
    mov al, [si]
    mov ah, [si+1]
    mov cx, 4
.l: mov byte [di], 0xF0
    mov [di+8], al
    mov byte [di+4], 0xF0
    mov [di+12], ah
    inc di
    loop .l
    ret

; Text: 40 columns of 6 pixels from x=8; the cell takes 8 pixels of it
build_text:
    call cbuf_set
    mov [cs:t_buf], di
    mov al, [cs:v_textfg]
    mov cl, 4
    shl al, cl
    or al, [cs:v_back]
    mov [cs:t_fg], al               ; colour byte: text colour on the backdrop
    xor bx, bx
.row:
    mov byte [cs:t_bits], 0
    xor dx, dx                      ; pixel 0..7 of the cell
.px:
    mov al, [cs:c_col]
    mov cl, 3
    shl al, cl
    add al, dl
    sub al, 8
    jb .off                         ; left border
    cmp al, 240
    jae .off                        ; right border
    xor ah, ah
    mov cl, 6
    div cl                          ; AL = column, AH = pixel in the char
    mov [cs:t_px], ah
    xor ah, ah
    mov di, ax
    mov al, [cs:c_row]
    mov cl, 40
    mul cl
    add di, ax
    add di, [cs:v_nt]
    mov al, [di+VRAM]               ; the character
    xor ah, ah
    mov cl, 3
    shl ax, cl
    add ax, bx
    add ax, [cs:v_pg]
    mov di, ax
    mov al, [di+VRAM]               ; its pattern row
    mov cl, [cs:t_px]
    shl al, cl
    and al, 0x80
    jz .off
    mov al, 0x80
    mov cl, dl
    shr al, cl
    or [cs:t_bits], al
.off:
    inc dx
    cmp dx, 8
    jb .px
    mov di, [cs:t_buf]
    mov al, [cs:t_bits]
    mov [di+bx], al
    mov al, [cs:t_fg]
    mov [di+bx+8], al
    inc bx
    cmp bx, 8
    jb .row
    ret

; colour byte -> resolved fg and bg (0 = the backdrop), for the drawing
; modules' tables: AL = byte -> AL = fg, AH = bg
split_col:
    mov ah, al
    and ah, 15
    jnz .b
    mov ah, [cs:v_back]
.b: push cx
    mov cl, 4
    shr al, cl
    pop cx
    test al, al
    jnz .f
    mov al, [cs:v_back]
.f: ret

; ---- sprites ------------------------------------------------------------
; read the attribute table; cells under the old and the new sprites are
; dirty (sprites are drawn again over freshly drawn cells every time)
vr_spr_prepare:
    ; anything to do at all?
    cmp byte [cs:v_sprchg], 0
    jne .go
    cmp byte [cs:v_anycell], 0
    jne .go
    ret
.go:
    mov byte [cs:v_sprchg], 0
    mov byte [cs:v_sprdraw], 1
    ; old boxes
    mov cl, [cs:n_box]
    xor ch, ch
    mov si, boxes
    jcxz .new
.ob:
    call mark_box
    add si, 4
    loop .ob
.new:
    mov al, [cs:v_last+1]
    mov byte [cs:s_size], 8
    test al, 2
    jz .s8
    mov byte [cs:s_size], 16
.s8:
    mov byte [cs:s_mag], 1
    test al, 1
    jz .m1
    mov byte [cs:s_mag], 2
.m1:
    mov al, [cs:s_size]
    mul byte [cs:s_mag]
    mov [cs:s_h], al                ; height = width in pixels
    mov si, [cs:v_sat]
    add si, VRAM
    xor bx, bx                      ; sprite number
    mov di, boxes
.sp:
    mov al, [si]                    ; Y
    cmp al, 0xD0
    je .end
    xor ah, ah
    cmp al, 0xE0
    jb .y1
    sub ax, 255                     ; above the top edge
    jmp .y2
.y1:
    inc ax
.y2:
    shl bx, 1
    mov [cs:s_top+bx], ax
    mov al, [si+1]                  ; X
    xor ah, ah
    test byte [si+3], 0x80
    jz .x1
    sub ax, 32                      ; early clock
.x1:
    mov [cs:s_x+bx], ax
    mov al, [si+2]                  ; pattern number
    cmp byte [cs:s_size], 16
    jne .p8
    and al, 0xFC
.p8:
    xor ah, ah
    mov cl, 3
    shl ax, cl
    add ax, [cs:v_spg]
    mov [cs:s_pat+bx], ax
    shr bx, 1
    mov al, [si+3]
    and al, 15
    mov [cs:s_col+bx], al
    ; box in cells: rows top/8 .. (top+h-1)/8, columns x/8 .. (x+w-1)/8, clipped
    push si
    push bx
    shl bx, 1
    mov ax, [cs:s_top+bx]
    mov dx, [cs:s_x+bx]
    pop bx
    call box_of                     ; writes 4 bytes at CS:DI (row0,row1,col0,col1)
    mov si, di
    call mark_box
    pop si
    add di, 4
    inc bx
    add si, 4
    cmp bx, 32
    jb .sp
.end:
    mov [cs:n_spr], bl
    mov ax, di
    sub ax, boxes
    shr ax, 1
    shr ax, 1
    mov [cs:n_box], al
    ret

; AX = top (signed), DX = left (signed), s_h = size: box at CS:DI,
; empty (row0 > row1) when off screen
box_of:
    push bx
    mov bl, [cs:s_h]
    xor bh, bh
    ; rows
    mov cx, ax
    add cx, bx
    dec cx                          ; bottom line
    cmp ax, 0
    jge .t
    xor ax, ax
.t: cmp cx, 191
    jle .b
    mov cx, 191
.b: cmp ax, cx
    jg .empty
    push cx
    mov cl, 3
    sar ax, cl
    pop cx
    mov [cs:di], al
    push ax
    mov ax, cx
    mov cl, 3
    sar ax, cl
    mov [cs:di+1], al
    pop ax
    ; columns
    mov cx, dx
    add cx, bx
    dec cx
    cmp dx, 0
    jge .l
    xor dx, dx
.l: cmp cx, 255
    jle .r
    mov cx, 255
.r: cmp dx, cx
    jg .empty
    mov ax, dx
    push cx
    mov cl, 3
    shr ax, cl
    pop cx
    mov [cs:di+2], al
    mov ax, cx
    mov cl, 3
    shr ax, cl
    mov [cs:di+3], al
    pop bx
    ret
.empty:
    mov word [cs:di], 0x00FF        ; row0 = FFh > row1 = 0
    pop bx
    ret

; mark the cells of the box at CS:SI dirty
mark_box:
    push cx
    push bx
    mov al, [cs:si]                 ; row0
    cmp al, [cs:si+1]
    ja .r
.rl:
    mov dl, [cs:si+2]               ; col0
.cl:
    mov bl, al
    xor bh, bh
    mov cl, 5
    shl bx, cl
    add bl, dl
    adc bh, 0
    MARK bx
    inc dl
    cmp dl, [cs:si+3]
    jbe .cl
    inc al
    cmp al, [cs:si+1]
    jbe .rl
.r: pop bx
    pop cx
    ret

; which lines of each sprite are shown (four per line), then paint them
; from the last to the first so that lower numbers end up in front
vr_spr_draw:
    cmp byte [cs:v_sprdraw], 0
    jne .go
    ret
.go:
    mov byte [cs:v_sprdraw], 0
    push es
    mov ax, cs
    mov es, ax
    mov di, s_count
    mov cx, 192/2
    xor ax, ax
    rep stosw
    mov di, s_vis
    mov cx, 32*2
    rep stosw
    pop es
    mov cl, [cs:n_spr]
    xor ch, ch
    jcxz .r
    xor bx, bx
.s: push cx
    shl bx, 1
    mov ax, [cs:s_top+bx]
    shr bx, 1
    xor dx, dx                      ; line in the sprite
.ln:
    mov si, ax
    add si, dx
    cmp si, 192
    jae .nx                         ; off screen (also negative)
    cmp byte [cs:s_count+si], 4
    jae .nx
    inc byte [cs:s_count+si]
    ; visible bit dx of sprite bx
    push bx
    mov cl, 2
    shl bx, cl
    mov di, dx
    mov cl, 3
    shr di, cl
    add bx, di
    mov cl, dl
    and cl, 7
    mov ch, 0x80
    shr ch, cl
    or [cs:s_vis+bx], ch
    pop bx
.nx:
    inc dx
    cmp dl, [cs:s_h]
    jb .ln
    inc bx
    pop cx
    loop .s
    ; paint, last sprite first
    mov bl, [cs:n_spr]
    xor bh, bh
.p: dec bx
    js .r
    cmp byte [cs:s_col+bx], 0
    je .p
    push bx
    call spr_paint
    pop bx
    jmp .p
.r: ret

; paint the visible lines of sprite BX
spr_paint:
    mov al, [cs:s_col+bx]
    mov [cs:l_col], al
    shl bx, 1
    mov ax, [cs:s_x+bx]
    mov [cs:l_x], ax
    mov ax, [cs:s_top+bx]
    mov [cs:l_top], ax
    mov ax, [cs:s_pat+bx]
    mov [cs:l_pat], ax
    shl bx, 1                       ; BX = 4 * sprite
    mov [cs:l_vis], bx
    xor dx, dx                      ; line in the sprite
.ln:
    mov bx, [cs:l_vis]
    mov di, dx
    mov cl, 3
    shr di, cl
    mov al, [cs:s_vis+bx+di]
    mov cl, dl
    and cl, 7
    shl al, cl
    test al, 0x80
    jz .nx
    push dx
    ; pattern row of this line (line / mag)
    mov ax, dx
    cmp byte [cs:s_mag], 2
    jne .m
    shr ax, 1
.m: mov si, ax                      ; row 0..15
    and si, 7
    mov cl, 3
    shr ax, cl
    shl ax, cl                      ; 0 or 8: lower half
    add si, ax
    add si, [cs:l_pat]
    mov ah, [si+VRAM]               ; left 8 pixels
    xor al, al
    cmp byte [cs:s_size], 16
    jne .one
    mov al, [si+16+VRAM]            ; right 8 pixels
.one:
    ; magnify: each bit twice -> 32 bits in DX:AX (leftmost = bit 31)
    cmp byte [cs:s_mag], 2
    jne .nomag
    mov si, ax
    mov al, ah
    xor ah, ah
    shl ax, 1
    mov di, ax
    mov dx, [cs:dbl+di]             ; left byte doubled
    mov ax, si
    xor ah, ah
    shl ax, 1
    mov di, ax
    mov ax, [cs:dbl+di]             ; right byte doubled
    jmp .go
.nomag:
    mov dx, ax
    xor ax, ax
.go:
    mov [cs:l_bits], ax
    mov [cs:l_bits+2], dx
    pop dx
    push dx
    mov ax, [cs:l_top]
    add ax, dx
    mov [cs:l_y], ax
    mov al, [cs:s_h]
    mov [cs:l_n], al
    call [cs:be_line]
    add word [cs:st_lines], 1
    adc word [cs:st_linesh], 0
    pop dx
.nx:
    inc dx
    cmp dl, [cs:s_h]
    jb .ln
    ret

; ---- drawing modules ----------------------------------------------------
be_select:
    mov bl, al
    xor bh, bh
    cmp bl, 4
    jbe .ok
    mov bl, 0
.ok:
    shl bx, 1
    mov ax, [cs:vsegs+bx]
    mov es, ax
    shl bx, 1
    shl bx, 1                       ; 4 vectors of 2 bytes: x8
    mov ax, [cs:vecs+bx]
    mov [cs:be_clear], ax
    mov ax, [cs:vecs+bx+2]
    mov [cs:be_cell], ax
    mov ax, [cs:vecs+bx+4]
    mov [cs:be_line], ax
    mov ax, [cs:vecs+bx+6]
    mov [cs:be_tables], ax
    ret

%include "be_vga.asm"
%include "be_cga.asm"
%include "be_text.asm"
%include "be_ega.asm"

vsegs:  dw 0xB800, 0xB800, 0xB800, 0xA000, 0xA000
vecs:   dw cga_clear, cga_cell, cga_line, cga_tables
        dw cga_clear, cga_cell, cga_line, cga_tables
        dw txt_clear, txt_cell, txt_line, txt_tables
        dw ega_clear, ega_cell, ega_line, ega_tables
        dw vga_clear, vga_cell, vga_line, vga_tables

; each bit doubled and the two bytes swapped: a word store puts the left
; four pixels first (CGA two bits a pixel)
dblx:
%assign i 0
%rep 256
%assign w 0
%assign b 0
%rep 8
%if (i >> b) & 1
%assign w w | (3 << (2*b))
%endif
%assign b b+1
%endrep
    dw ((w >> 8) & 0xFF) | ((w & 0xFF) << 8)
%assign i i+1
%endrep

; each bit as a byte (00h / FFh), leftmost first: 8 bytes a pattern (VGA)
expb:
%assign i 0
%rep 256
%assign b 7
%rep 8
%if (i >> b) & 1
    db 0xFF
%else
    db 0
%endif
%assign b b-1
%endrep
%assign i i+1
%endrep

; each bit doubled: byte -> word, high byte = left half
dbl:
%assign i 0
%rep 256
%assign w 0
%assign b 0
%rep 8
%if (i >> b) & 1
%assign w w | (3 << (2*b))
%endif
%assign b b+1
%endrep
    dw w
%assign i i+1
%endrep

; ---- state --------------------------------------------------------------
v_scr:      dw 0
v_skip:     db 0
v_bmode:    db 0
v_started:  db 0
v_full:     db 0
v_any:      db 0
v_anycell:  db 0
v_allcells: db 0
v_anypat:   db 0
v_sprchg:   db 0
v_sprdraw:  db 0
v_type:     db 0
v_back:     db 0
v_textfg:   db 0
v_g2full:   db 0
v_last:     times 8 db 0
            align 2
v_nt:       dw 0
v_pg:       dw 0
v_ct:       dw 0
v_sat:      dw 0
v_spg:      dw 0
r_lo:       dw 0
r_hi:       dw 0
be_clear:   dw 0
be_cell:    dw 0
be_line:    dw 0
c_col:      db 0
c_row:      db 0
t_fg:       db 0
            align 2
t_buf:      dw 0
c_patp:     dw 0
c_colp:     dw 0
c_colstep:  dw 0
v_tabkey:   dw 0xFFFF
be_tables:  dw 0
; per colour byte (fg << 4 | bg): video words for fg and bg, on even and
; odd screen lines (the monochrome dither differs); VGA uses the first pair
fgw0:       times 256 dw 0
bgw0:       times 256 dw 0
fgw1:       times 256 dw 0
bgw1:       times 256 dw 0
t_bits:     db 0
t_px:       db 0
s_size:     db 0
s_mag:      db 0
s_h:        db 0
n_spr:      db 0
n_box:      db 0
            align 2
s_top:      times 32 dw 0
s_x:        times 32 dw 0
s_pat:      times 32 dw 0
s_col:      times 32 db 0
s_vis:      times 32*4 db 0
s_count:    times 192 db 0
boxes:      times 32*4 db 0
l_col:      db 0
l_n:        db 0
            align 2
l_x:        dw 0
l_y:        dw 0
l_top:      dw 0
l_pat:      dw 0
l_vis:      dw 0
l_bits:     dd 0
m_src:      dw 0
dcount:     dw 0                    ; bytes used in dlist
dlist:      times 768 dw 0          ; cells to draw
cdirty:     times 768 db 0
pdirty:     times 768 db 0
; what is on screen now: names, patterns, colours (Graphics II size)
sh_name:    times 768 db 0
sh_pg:      times 0x1800 db 0
sh_ct:      times 0x1800 db 0
