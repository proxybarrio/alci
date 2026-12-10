; ---- CGA 640x200 two colours or 320x200 four: both 80 bytes a line,
; even lines at B800:0000, odd at B800:2000, two bits for each TMS pixel.
; 320x200: the two bits are the colour (0-3, vr_map: TMS -> CGA colour).
; 640x200: they are two dots, a dither pattern by brightness (vr_map:
; TMS -> level 0-4), alternating with the line so that the middle levels
; mix. Picture at TMS (0,0) = byte 8 of line 4.

cga4w:      dw 0x0000, 0x5555, 0xAAAA, 0xFFFF
; level 0-4 -> dot pair on even lines, on odd lines
mono_pat:   db 0,0, 2,0, 2,1, 3,1, 3,3
v_par:      db 0

cga_rowaddr:                    ; AL = screen line -> DI = its first byte, v_par
    push ax
    push dx
    xor ah, ah
    mov dl, al
    and dl, 1
    mov [cs:v_par], dl
    shr ax, 1
    mov dx, 80
    mul dx
    mov di, ax
    cmp byte [cs:v_par], 0
    je .e
    add di, 0x2000
.e: pop dx
    pop ax
    ret

cga_cw:                         ; AL = TMS colour -> AX = its 2 bits, x8, on this line
    push bx
    mov bl, al
    xor bh, bh
    mov bl, [cs:vr_map+bx]
    cmp byte [cs:v_bmode], 1
    jne .c
    shl bl, 1
    add bl, [cs:v_par]
    mov bl, [cs:mono_pat+bx]
.c: shl bx, 1
    mov ax, [cs:cga4w+bx]
    pop bx
    ret

cga_clear:                      ; AL = backdrop
    mov bl, al
    mov byte [cs:v_par], 0
    call cga_cw
    xor di, di
    mov cx, 4000
    rep stosw
    mov byte [cs:v_par], 1
    mov al, bl
    call cga_cw
    mov di, 0x2000
    mov cx, 4000
    rep stosw
    ret

cga_tables:                     ; colour byte -> words for fg and bg, even and odd lines
    xor bx, bx
.l: mov al, bl
    call split_col
    mov [cs:t_px], ah           ; bg
    push bx
    shl bx, 1
    mov byte [cs:v_par], 0
    push ax
    call cga_cw
    mov [cs:fgw0+bx], ax
    mov byte [cs:v_par], 1
    pop ax
    push ax
    call cga_cw
    mov [cs:fgw1+bx], ax
    mov al, [cs:t_px]
    mov byte [cs:v_par], 0
    call cga_cw
    mov [cs:bgw0+bx], ax
    mov al, [cs:t_px]
    mov byte [cs:v_par], 1
    call cga_cw
    mov [cs:bgw1+bx], ax
    pop ax
    pop bx
    inc bx
    cmp bx, 256
    jb .l
    ret

cga_cell:                       ; c_col, c_row, c_patp, c_colp, c_colstep
    mov al, [cs:c_row]
    xor ah, ah
    shl ax, 1
    shl ax, 1
    add ax, 2                   ; first line of the cell, in bank 0 (line 4 on)
    mov dx, 80
    mul dx
    add ax, 8
    mov di, ax
    mov al, [cs:c_col]
    xor ah, ah
    shl ax, 1
    add di, ax
    mov si, [cs:c_patp]
    mov bp, [cs:c_colp]
    mov cx, 4
    cmp word [cs:c_colstep], 0
    jne .p
    cmp byte [cs:v_bmode], 0
    jne .p
    ; one colour byte for the whole cell (Graphics I), 320x200: look it up once
    mov bl, [ds:bp]
    xor bh, bh
    shl bx, 1
    mov dx, [cs:fgw0+bx]
    mov bp, [cs:bgw0+bx]
    xor dx, bp                  ; DX = fg ^ bg, BP = bg
.q: mov bl, [si]
    xor bh, bh
    shl bx, 1
    mov ax, [cs:dblx+bx]
    and ax, dx
    xor ax, bp
    mov [es:di], ax
    mov bl, [si+1]
    xor bh, bh
    shl bx, 1
    mov ax, [cs:dblx+bx]
    and ax, dx
    xor ax, bp
    mov [es:di+0x2000], ax
    add si, 2
    add di, 80
    loop .q
    ret
.p: mov bl, [ds:bp]             ; even line
    xor bh, bh
    shl bx, 1
    mov dx, [cs:fgw0+bx]
    mov ax, [cs:bgw0+bx]
    xor dx, ax
    mov bl, [si]
    xor bh, bh
    shl bx, 1
    and dx, [cs:dblx+bx]
    xor ax, dx                  ; bg ^ ((fg ^ bg) & pattern)
    mov [es:di], ax
    inc si
    add bp, [cs:c_colstep]
    mov bl, [ds:bp]             ; odd line, other bank
    xor bh, bh
    shl bx, 1
    mov dx, [cs:fgw1+bx]
    mov ax, [cs:bgw1+bx]
    xor dx, ax
    mov bl, [si]
    xor bh, bh
    shl bx, 1
    and dx, [cs:dblx+bx]
    xor ax, dx
    mov [es:di+0x2000], ax
    inc si
    add bp, [cs:c_colstep]
    add di, 80
    loop .p
    ret

cga_line:
    mov al, [cs:l_y]
    add al, 4
    call cga_rowaddr
    mov al, [cs:l_col]
    call cga_cw
    and al, 3
    ror al, 1
    ror al, 1                   ; the two bits at the top
    mov [cs:t_px], al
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
    push ax
    push cx
    mov bx, si
    shr bx, 1
    shr bx, 1
    add bx, di
    mov cx, si
    and cx, 3
    shl cx, 1
    mov ah, 0xC0
    shr ah, cl
    mov al, [cs:t_px]
    shr al, cl
    not ah
    and [es:bx+8], ah
    or [es:bx+8], al
    pop cx
    pop ax
.n: inc si
    loop .p
    ret
