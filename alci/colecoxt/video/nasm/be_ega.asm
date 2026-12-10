; ---- EGA 320x200, 16 colours (mode 0Dh): four bit planes, 40 bytes a
; line each, at A000h. vr_map: TMS colour -> EGA colour (the default
; palette is the CGA one). Picture at byte 4 of line 4.
; Cells: write mode 0, one plane at a time through the map mask, 8 rows a
; plane. Sprite pixels: write mode 2 with the bit mask on the pixel (a read
; first loads the latches with the other pixels of the byte).

%macro EGA_SEQ 2                ; sequencer register %1 = %2
    mov dx, 0x3C4
    mov ax, (%2 << 8) | %1
    out dx, ax
%endmacro
%macro EGA_GC 2                 ; graphics controller register %1 = %2
    mov dx, 0x3CE
    mov ax, (%2 << 8) | %1
    out dx, ax
%endmacro

ega_tables:                     ; per colour byte and plane: FFh/00h for fg and bg
    xor bx, bx
.l: mov al, bl
    call split_col
    push bx
    mov cl, ah
    xor ah, ah
    mov si, ax
    mov dl, [cs:vr_map+si]      ; fg EGA colour
    mov al, cl
    mov si, ax
    mov dh, [cs:vr_map+si]      ; bg EGA colour
    shl bx, 1
    shl bx, 1                   ; 4 bytes per colour byte
    mov cx, 4
.k: xor al, al
    shr dl, 1
    sbb al, 0                   ; FFh if this plane's bit of fg is set
    mov [cs:egaf+bx], al
    xor al, al
    shr dh, 1
    sbb al, 0
    mov [cs:egab+bx], al
    inc bx
    loop .k
    pop bx
    inc bx
    cmp bx, 256
    jb .l
    ret
egaf equ fgw0                   ; 1 KB each (fgw0+bgw0, fgw1+bgw1)
egab equ fgw1

ega_clear:                      ; AL = backdrop
    mov bl, al
    xor bh, bh
    mov bl, [cs:vr_map+bx]
    EGA_GC 1, 0                 ; no set/reset
    EGA_GC 5, 0                 ; write mode 0
    EGA_GC 8, 0xFF              ; all bits
    mov cl, 0
.k: mov ah, 1
    shl ah, cl
    mov al, 2
    mov dx, 0x3C4
    out dx, ax                  ; map mask: plane cl
    mov al, bl
    shr al, cl
    and al, 1
    neg al                      ; 00h or FFh
    mov ah, al
    xor di, di
    push cx
    mov cx, 4000
    rep stosw
    pop cx
    inc cl
    cmp cl, 4
    jb .k
    EGA_SEQ 2, 0x0F
    ret

ega_cell:
    EGA_GC 5, 0
    EGA_GC 8, 0xFF
    mov al, [cs:c_row]
    xor ah, ah
    mov cl, 3
    shl ax, cl
    add ax, 4
    mov dx, 40
    mul dx
    add al, [cs:c_col]
    adc ah, 0
    add ax, 4
    mov di, ax
    xor cx, cx                  ; plane
.k: mov ah, 1
    shl ah, cl
    mov al, 2
    mov dx, 0x3C4
    out dx, ax
    mov si, [cs:c_patp]
    mov bp, [cs:c_colp]
    push di
    mov dx, 8
.r: mov bl, [ds:bp]
    xor bh, bh
    shl bx, 1
    shl bx, 1
    add bx, cx
    mov al, [cs:egaf+bx]
    mov ah, [cs:egab+bx]
    xor al, ah                  ; byte = bg ^ ((fg ^ bg) & pattern)
    and al, [si]
    xor al, ah
    mov [es:di], al
    inc si
    add bp, [cs:c_colstep]
    add di, 40
    dec dx
    jnz .r
    pop di
    inc cx
    cmp cx, 4
    jb .k
    EGA_SEQ 2, 0x0F
    ret

ega_line:
    EGA_GC 5, 2                 ; write mode 2
    mov ax, [cs:l_y]
    add ax, 4
    mov dx, 40
    mul dx
    add ax, 4
    mov di, ax
    mov bl, [cs:l_col]
    xor bh, bh
    mov bl, [cs:vr_map+bx]
    mov [cs:t_px], bl
    mov si, [cs:l_x]
    mov cl, [cs:l_n]
    xor ch, ch
.p: shl word [cs:l_bits], 1
    rcl word [cs:l_bits+2], 1
    jnc .n
    cmp si, 256
    jae .n
    push cx
    mov cx, si
    and cl, 7
    mov ah, 0x80
    shr ah, cl
    mov al, 8
    mov dx, 0x3CE
    out dx, ax                  ; bit mask: this pixel
    mov bx, si
    mov cl, 3
    shr bx, cl
    mov al, [es:bx+di]          ; latches
    mov al, [cs:t_px]
    mov [es:bx+di], al
    pop cx
.n: inc si
    loop .p
    EGA_GC 8, 0xFF
    EGA_GC 5, 0
    ret
