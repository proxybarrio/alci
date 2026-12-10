; ---- CGA 160x100, 16 colours: 80x25 text mode with two-line characters
; (the loader sets the CRTC for 100 rows and turns blinking off), every
; character the right half block DEh: the attribute's background colour is
; the left dot, the foreground the right one. The TMS picture is halved
; both ways (one dot per 2x2 pixels, the top-left one): 128x96 dots at
; character column 8, row 2. vr_map: TMS colour -> CGA colour.

txt_attr:                       ; AL = left TMS colour, AH = right -> AL = attribute
    push bx
    mov bl, al
    xor bh, bh
    mov al, [cs:vr_map+bx]
    mov bl, ah
    mov ah, [cs:vr_map+bx]
    push cx
    mov cl, 4
    shl al, cl
    pop cx
    or al, ah
    pop bx
    ret

txt_clear:                      ; AL = backdrop
    mov ah, al
    call txt_attr
    mov ah, al
    mov al, 0xDE
    xor di, di
    mov cx, 8000
    rep stosw
    ret

; DI = attribute byte of character (column AL, screen row AH)
txt_addr:
    push dx
    mov dl, al
    mov al, ah
    xor ah, ah
    mov dh, 80
    mul dh
    add al, dl
    adc ah, 0
    shl ax, 1
    inc ax
    mov di, ax
    pop dx
    ret

txt_tables:                     ; colour byte -> CGA colours of fg and bg (low bytes)
    xor bx, bx
.l: mov al, bl
    call split_col
    push bx
    shl bx, 1
    push bx
    mov bl, al
    xor bh, bh
    mov dl, [cs:vr_map+bx]
    mov bl, ah
    mov dh, [cs:vr_map+bx]
    pop bx
    mov [cs:fgw0+bx], dl
    mov [cs:bgw0+bx], dh
    pop bx
    inc bx
    cmp bx, 256
    jb .l
    ret

%macro TPICK 2                  ; AH = fg (DL) or bg (DH) by bit %1 of AL; into %2
    mov %2, dh
    test al, %1
    jz %%b
    mov %2, dl
%%b:
%endmacro

txt_cell:
    mov al, [cs:c_col]
    shl al, 1
    add al, 8
    mov ah, [cs:c_row]
    shl ah, 1
    shl ah, 1
    add ah, 2
    call txt_addr
    mov si, [cs:c_patp]
    mov bp, [cs:c_colp]
    mov cx, 4                   ; TMS rows 0, 2, 4, 6 of the cell
.r: mov bl, [ds:bp]
    xor bh, bh
    shl bx, 1
    mov dl, [cs:fgw0+bx]
    mov dh, [cs:bgw0+bx]
    mov al, [si]
    TPICK 0x80, ah
    TPICK 0x20, bl
    push cx
    mov cl, 4
    shl ah, cl
    or ah, bl
    mov [es:di], ah
    TPICK 0x08, ah
    TPICK 0x02, bl
    shl ah, cl
    pop cx
    or ah, bl
    mov [es:di+2], ah
    add si, 2
    add bp, [cs:c_colstep]
    add bp, [cs:c_colstep]
    add di, 160
    loop .r
    ret

txt_line:
    mov ax, [cs:l_y]
    test al, 1
    jnz .r                      ; only even lines are shown
    shr al, 1
    add al, 2
    mov [cs:t_bits], al         ; screen row
    mov si, [cs:l_x]
    mov cl, [cs:l_n]
    xor ch, ch
    mov ax, [cs:l_bits]
    mov dx, [cs:l_bits+2]
.p: shl ax, 1
    rcl dx, 1
    jnc .n
    cmp si, 256
    jae .n
    test si, 1
    jnz .n                      ; only even pixels are shown
    push ax
    push cx
    push dx
    mov ax, si
    shr al, 1                   ; dot 0..127
    mov cl, al
    shr al, 1
    add al, 8
    mov ah, [cs:t_bits]
    call txt_addr
    mov bl, [cs:l_col]
    xor bh, bh
    mov al, [cs:vr_map+bx]
    test cl, 1
    jnz .right
    mov cl, 4
    shl al, cl
    and byte [es:di], 0x0F
    or [es:di], al
    jmp .d
.right:
    and byte [es:di], 0xF0
    or [es:di], al
.d: pop dx
    pop cx
    pop ax
.n: inc si
    loop .p
.r: ret
