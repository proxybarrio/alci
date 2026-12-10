; ---- VGA 320x200, 256 colours: one byte per pixel, the TMS colours as
; they are (the loader sets DAC entries 0-15 to the TMS9918 palette)
; picture at (32,4); backdrop all around

vga_clear:                      ; AL = backdrop
    mov ah, al
    xor di, di
    mov cx, 32000
    rep stosw
    ret

vga_tables:                     ; colour byte -> fg, bg bytes doubled into words
    xor bx, bx
.l: mov al, bl
    call split_col
    mov dl, al
    mov dh, al
    mov cl, ah
    mov ch, ah
    push bx
    shl bx, 1
    mov [cs:fgw0+bx], dx
    mov [cs:bgw0+bx], cx
    pop bx
    inc bx
    cmp bx, 256
    jb .l
    ret

vga_cell:                       ; c_col, c_row, c_patp, c_colp, c_colstep
    mov al, [cs:c_row]
    xor ah, ah
    mov cl, 3
    shl ax, cl
    add ax, 4
    mov dx, 320
    mul dx
    mov di, ax
    mov al, [cs:c_col]
    xor ah, ah
    mov cl, 3
    shl ax, cl
    add di, ax
    add di, 32
    mov si, [cs:c_patp]
    mov bp, [cs:c_colp]
    mov cx, 8
.r: push cx
    mov bl, [ds:bp]
    xor bh, bh
    shl bx, 1
    mov dx, [cs:fgw0+bx]
    mov cx, [cs:bgw0+bx]
    xor dx, cx                  ; fg ^ bg
    mov bl, [si]
    xor bh, bh
    shl bx, 1
    shl bx, 1
    shl bx, 1
    mov ax, [cs:expb+bx]        ; pixel = bg ^ ((fg ^ bg) & bit)
    and ax, dx
    xor ax, cx
    stosw
    mov ax, [cs:expb+bx+2]
    and ax, dx
    xor ax, cx
    stosw
    mov ax, [cs:expb+bx+4]
    and ax, dx
    xor ax, cx
    stosw
    mov ax, [cs:expb+bx+6]
    and ax, dx
    xor ax, cx
    stosw
    add di, 320-8
    inc si
    add bp, [cs:c_colstep]
    pop cx
    loop .r
    ret

vga_line:                       ; l_y, l_x, l_bits (leftmost = bit 31), l_n, l_col
    mov ax, [cs:l_y]
    add ax, 4
    mov dx, 320
    mul dx
    mov di, ax
    add di, 32
    mov si, [cs:l_x]
    mov ax, [cs:l_bits]
    mov dx, [cs:l_bits+2]
    mov cl, [cs:l_n]
    xor ch, ch
    mov bl, [cs:l_col]
.p: shl ax, 1
    rcl dx, 1
    jnc .n
    cmp si, 256
    jae .n                      ; off the picture (negative too)
    mov bp, si
    mov [es:bp+di], bl
.n: inc si
    loop .p
    ret
