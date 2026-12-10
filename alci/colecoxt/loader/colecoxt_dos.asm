; COLECOXT.COM: DOS loader of ColecoXT games (PC XT, 8088, and up).
; The same job as colecoxt.c, in assembly, so that a DOS build exists
; without a 16-bit C compiler. nasm -f bin -o COLECOXT.COM colecoxt_dos.asm
;
;   COLECOXT GAME.CXT CART.COL [-b BIOS.ROM] [-m 1-5] [-s 0-3] [-n] [-l] [-p] [-t] [-a] [-q] [-f] [-v VIDEO.BIN]
;
; -p: 50 frames a second, as the PAL (European) console; 60 without it.
; -s, -n, -l change the video options the game file brings (mkcxt --vopts):
; -s frames skipped between two drawn, -n no limit of 4 sprites a line (no
; flicker), -l the limit of the real chip.
; -f: at the end, the speed the game ran at (its frames against the 60 Hz clock)
;
; It reads the files into memory, lets CXIO.BIN (the PC drivers, written
; in a88) take the timer, the keyboard and the display, and calls pc_start
; inside GAME.CXT, which runs the game until Esc; then CXIO.BIN gives the
; machine back.

cpu 8086
org 0x100

H_FLAGS     equ 6
H_CODE_OFF  equ 8
H_CODE_LEN  equ 12
H_TAB_OFF   equ 16
H_STUB_OFF  equ 20
H_PARAMS    equ 24
H_START     equ 26
H_3D9       equ 32
H_VOPTS     equ 33
H_MAPS      equ 48
H_SCRATCH   equ 30
; CXIO.BIN (a88 -mflat): entries at 3 * k, far-called:
; par (AX = offset of the parameter block: rt_cs, rt_par, scratch (words),
; mode, flags, 3D9h), install, restore, detect, video
X_PAR       equ 0
X_INSTALL   equ 3
X_RESTORE   equ 6
X_DETECT    equ 9
X_VIDEO     equ 12

main:
    mov sp, stack_top
    mov ah, 0x4A                ; keep 64 KB for this program, free the rest
    mov bx, 0x1000
    int 0x21
    call parse
    cmp word [a_cxt], 0
    je usage
    cmp word [a_cart], 0
    je usage
    ; GAME.CXT header
    mov dx, [a_cxt]
    call fopen
    mov [fd], ax
    mov bx, ax
    mov ah, 0x3F
    mov cx, 256
    mov dx, hdr
    int 0x21
    jc bad_cxt
    cmp ax, 256
    jne bad_cxt
    cmp word [hdr], 'CX'
    jne bad_cxt
    cmp word [hdr+2], 'T1'
    jne bad_cxt
    test byte [hdr+H_FLAGS], 1
    jz .nb
    cmp word [a_bios], 0
    jne .nb
    mov dx, m_needbios
    jmp fail
.nb:
    ; memory: Z80 space, table, code, video engine
    mov bx, 0x1000
    call alloc
    mov [zseg], ax
    mov es, ax                  ; the Z80 space starts at zero
    xor di, di
    xor ax, ax
    mov cx, 0x8000
    rep stosw
    mov bx, 0x1000
    call alloc
    mov [tseg], ax
    mov ax, [hdr+H_CODE_LEN]
    add ax, 15
    mov cl, 4
    shr ax, cl
    mov bx, ax
    call alloc
    mov [cseg], ax
    ; code, table, BIOS stand-in
    mov ax, [hdr+H_CODE_OFF]
    mov dx, [hdr+H_CODE_OFF+2]
    call fseek
    mov cx, [hdr+H_CODE_LEN]
    mov es, [cseg]
    xor di, di
    call fread
    mov ax, [hdr+H_TAB_OFF]
    mov dx, [hdr+H_TAB_OFF+2]
    call fseek
    mov cx, 0x8000
    mov es, [tseg]
    xor di, di
    call fread
    mov cx, 0x8000
    mov di, 0x8000
    call fread
    test byte [hdr+H_FLAGS], 1
    jnz .nostub
    mov ax, [hdr+H_STUB_OFF]
    mov dx, [hdr+H_STUB_OFF+2]
    call fseek
    mov cx, 0x2000
    mov es, [zseg]
    xor di, di
    call fread
.nostub:
    call fclose
    ; console BIOS
    mov dx, [a_bios]
    test dx, dx
    jz .nobios
    call fopen
    mov [fd], ax
    mov cx, 0x2000
    mov es, [zseg]
    xor di, di
    call fread_upto
    call fclose
.nobios:
    ; cartridge at 8000h
    mov dx, [a_cart]
    call fopen
    mov [fd], ax
    mov cx, 0x8000
    mov es, [zseg]
    mov di, 0x8000
    call fread_upto
    call fclose
    mov es, [zseg]
    mov ax, [es:0x8000]
    cmp ax, 0x55AA
    je .cok
    cmp ax, 0xAA55
    je .cok
    mov dx, m_notcart
    jmp fail
.cok:
    ; video engine
    mov dx, [a_video]
    call fopen
    mov [fd], ax
    mov bx, ax
    mov ax, 0x4202              ; size
    xor cx, cx
    xor dx, dx
    int 0x21
    mov [vlen], ax
    xor ax, ax
    xor dx, dx
    call fseek
    mov ax, [vlen]
    add ax, 15
    mov cl, 4
    shr ax, cl
    mov bx, ax
    call alloc
    mov [vseg], ax
    mov cx, [vlen]
    mov es, ax
    xor di, di
    call fread
    call fclose
    ; the drivers
    mov dx, a_cxio
    call fopen
    mov [fd], ax
    mov bx, ax
    mov ax, 0x4202
    xor cx, cx
    xor dx, dx
    int 0x21
    mov [xlen], ax
    xor ax, ax
    xor dx, dx
    call fseek
    mov ax, [xlen]
    add ax, 15
    mov cl, 4
    shr ax, cl
    mov bx, ax
    call alloc
    mov [xseg], ax
    mov cx, [xlen]
    mov es, ax
    xor di, di
    call fread
    call fclose
    ; adapter
    mov bx, X_DETECT
    call xcall
    mov [card], al
    ; display mode
    cmp byte [mode], 0
    jne .have
    call menu
.have:
    ; colour map into the engine, parameters into pc.asm
    mov al, [mode]
    dec al
    mov cl, 4
    shl al, cl
    xor ah, ah
    mov si, hdr+H_MAPS
    add si, ax
    mov es, [vseg]
    mov di, 8
    mov cx, 16
    rep movsb
    mov es, [cseg]
    mov di, [hdr+H_PARAMS]
    mov ax, [zseg]
    stosw
    mov ax, [tseg]
    stosw
    mov ax, [vseg]
    stosw
    mov al, [mode]
    dec al
    stosb
    mov al, [flags]
    or al, 1                    ; DOS: keep the BIOS clock running
    stosb
    mov al, [hdr+H_3D9]
    stosb
    mov al, [hdr+H_VOPTS]       ; the game's own video options (mkcxt --vopts)
    mov ah, [skip]
    cmp ah, 0xFF
    je .sk
    and al, 0xFC                ; -s given: it replaces the frames skipped
    or al, ah
.sk:cmp byte [nolim], 1
    jne .nl
    or al, 4                    ; -n: no limit of 4 sprites a line
.nl:cmp byte [nolim], 2
    jne .nl2
    and al, 0xFB                ; -l: the limit of the real chip
.nl2:
    stosb
    ; the drivers' parameters, then the machine to them
    mov bx, X_PAR
    call xcall
    mov di, ax
    mov es, [xseg]
    mov ax, [cseg]
    stosw
    mov ax, [hdr+H_PARAMS]
    stosw
    mov ax, [hdr+H_SCRATCH]
    stosw
    mov al, [mode]
    dec al
    stosb
    mov al, [flags]
    or al, 1
    stosb
    mov al, [hdr+H_3D9]
    stosb
    mov bx, X_INSTALL
    call xcall
    mov bx, X_VIDEO
    call xcall
    mov ax, [hdr+H_START]
    mov [farp], ax
    mov ax, [cseg]
    mov [farp+2], ax
    call far [farp]             ; the game, until Esc
    mov bx, X_RESTORE
    call xcall
    cmp byte [showf], 0
    je .bye
    call speed
.bye:
    mov ax, 0x4C00
    int 0x21

; -f: speed = frames of the game / timer ticks (frame interrupts taken if
; the game uses them, otherwise the frames the runtime saw)
speed:
    mov es, [cseg]
    mov bx, [hdr+H_PARAMS]
    mov ax, [es:bx+84]
    mov dx, [es:bx+86]
    mov cx, ax
    or cx, dx
    jnz .n
    mov ax, [es:bx+88]
    mov dx, [es:bx+90]
.n: mov si, [es:bx+80]
    mov di, [es:bx+82]
.sh: test di, di                ; both to 16 bits, ticks under 655
    jnz .s1
    cmp si, 655
    jb .ok
.s1: shr di, 1
    rcr si, 1
    shr dx, 1
    rcr ax, 1
    jmp .sh
.ok: test si, si
    jz .r
    mov cx, 100
    mul cx                      ; frames * 100 (frames <= ticks: fits)
    div si
    push ax
    mov dx, m_speed
    mov ah, 9
    int 0x21
    pop ax
    call pdec
    mov dx, m_pct
    mov ah, 9
    int 0x21
.r: ret
pdec:                           ; AX in decimal
    mov bx, 10
    xor cx, cx
.d: xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz .d
.p: pop dx
    add dl, '0'
    mov ah, 2
    int 0x21
    loop .p
    ret

; far call of the CXIO.BIN entry at xseg:BX
xcall:
    mov [farp], bx
    mov ax, [xseg]
    mov [farp+2], ax
    call far [farp]
    ret

usage:
    mov dx, m_usage
fail:
    mov ah, 9
    int 0x21
    mov ax, 0x4C01
    int 0x21
bad_cxt:
    mov dx, m_badcxt
    jmp fail

; ---- the menu --------------------------------------------------------------
menu:
    mov dx, m_menu
    mov ah, 9
    int 0x21
    cmp byte [card], 1
    jae .e
    mov dx, m_absent
    mov ah, 9
    int 0x21
.e: mov dx, m_menu2
    mov ah, 9
    int 0x21
    cmp byte [card], 2
    jae .v
    mov dx, m_absent
    mov ah, 9
    int 0x21
.v: mov dx, m_menu3
    mov ah, 9
    int 0x21
    mov ah, 1                   ; one key, echoed
    int 0x21
    sub al, '0'
    cmp al, 1
    jb .def
    cmp al, 5
    jbe .ok
.def:
    mov al, 1
.ok:
    mov [mode], al
    ret

; ---- files -----------------------------------------------------------------
fopen:                          ; DX = name -> AX = handle
    mov ax, 0x3D00
    int 0x21
    jc .e
    ret
.e: mov si, dx
    mov dx, m_open
    mov ah, 9
    int 0x21
.p: lodsb
    test al, al
    jz .x
    mov dl, al
    mov ah, 2
    int 0x21
    jmp .p
.x: mov dx, m_crlf
    jmp fail
fseek:                          ; DX:AX = offset
    mov cx, dx
    mov dx, ax
    mov bx, [fd]
    mov ax, 0x4200
    int 0x21
    ret
fread:                          ; CX bytes to ES:DI, all of them
    call fread_upto
    cmp ax, cx
    je .ok
    mov dx, m_short
    jmp fail
.ok: ret
fread_upto:                     ; up to CX bytes to ES:DI; AX = bytes read
    push ds
    mov bx, [fd]
    mov dx, di
    push es
    pop ds
    mov ah, 0x3F
    int 0x21
    pop ds
    jnc .ok
    xor ax, ax
.ok: ret
fclose:
    mov bx, [fd]
    mov ah, 0x3E
    int 0x21
    ret
alloc:                          ; BX paragraphs -> AX segment
    mov ah, 0x48
    int 0x21
    jc .e
    ret
.e: mov dx, m_mem
    jmp fail

; ---- command line ------------------------------------------------------------
; words are cut in place in the PSP tail (a 0 after each)
parse:
    mov si, 0x81
.next:
    call skipsp
    cmp al, 13
    je .done
    cmp al, '-'
    je .opt
    mov bx, si
    call word_end
    cmp word [a_cxt], 0
    jne .c2
    mov [a_cxt], bx
    jmp .next
.c2: cmp word [a_cart], 0
    jne .next
    mov [a_cart], bx
    jmp .next
.opt:
    mov al, [si+1]
    or al, 0x20
    add si, 2
    cmp al, 't'
    jne .o1
    or byte [flags], 2
    jmp .next
.o1: cmp al, 'a'
    jne .o1q
    or byte [flags], 0x10       ; AdLib / Sound Blaster
    jmp .next
.o1q: cmp al, 'q'
    jne .op
    or byte [flags], 4
    jmp .next
.op: cmp al, 'p'
    jne .of
    or byte [flags], 8          ; 50 Hz, as the PAL console
    jmp .next
.of: cmp al, 'f'
    jne .on
    mov byte [showf], 1
    jmp .next
.on: cmp al, 'n'
    jne .ol
    mov byte [nolim], 1
    jmp .next
.ol: cmp al, 'l'
    jne .of2
    mov byte [nolim], 2
    jmp .next
.of2:cmp al, 'f'
    jne .o2
    mov byte [showf], 1
    jmp .next
.o2: push ax
    call skipsp
    mov bx, si
    call word_end
    pop ax
    cmp al, 'b'
    jne .o3
    mov [a_bios], bx
    jmp .next
.o3: cmp al, 'v'
    jne .o4
    mov [a_video], bx
    jmp .next
.o4: mov dl, [bx]
    sub dl, '0'
    cmp al, 'm'
    jne .o5
    cmp dl, 1
    jb .next
    cmp dl, 5
    ja .next
    mov [mode], dl
    jmp .next
.o5: cmp al, 's'
    jne .next
    and dl, 3
    mov [skip], dl
    jmp .next
.done:
    ret
skipsp:                         ; SI past blanks; AL = the character there
.l: mov al, [si]
    cmp al, ' '
    je .s
    cmp al, 9
    jne .r
.s: inc si
    jmp .l
.r: ret
word_end:                       ; SI past a word, a 0 written after it
.l: mov al, [si]
    cmp al, ' '
    je .e
    cmp al, 9
    je .e
    cmp al, 13
    je .last
    inc si
    jmp .l
.e: mov byte [si], 0
    inc si
    ret
.last:
    mov byte [si], 0            ; the 13 becomes the end of the word...
    mov byte [si+1], 13         ; ...and the end of the line moves one on
    inc si
    ret

; ---- data -----------------------------------------------------------------------
m_usage:    db 'usage: COLECOXT GAME.CXT CART.COL [-b BIOS.ROM] [-m 1-5] [-s 0-3] [-n] [-l] [-p] [-t] [-a] [-q] [-f] [-v VIDEO.BIN]', 13, 10, '$'
m_speed:    db 'ColecoXT: speed $'
m_pct:      db '% of the console', 13, 10, '$'
m_badcxt:   db 'colecoxt: not a ColecoXT game', 13, 10, '$'
m_needbios: db 'colecoxt: this game needs the console BIOS (-b)', 13, 10, '$'
m_notcart:  db 'colecoxt: not a ColecoVision cartridge', 13, 10, '$'
m_open:     db 'colecoxt: cannot open $'
m_short:    db 'colecoxt: file too short', 13, 10, '$'
m_mem:      db 'colecoxt: not enough memory', 13, 10, '$'
m_crlf:     db 13, 10, '$'
m_menu:     db 'ColecoXT: display mode', 13, 10
            db '  1  CGA 320x200, 4 colours (standard)', 13, 10
            db '  2  CGA 640x200, monochrome', 13, 10
            db '  3  CGA 160x100, 16 colours', 13, 10
            db '  4  EGA 320x200, 16 colours'
m_noega:    db '$'
m_menu2:    db 13, 10, '  5  VGA 320x200$'
m_menu3:    db 13, 10, 'Choice [1]: $'
m_absent:   db '  (adapter not found)$'
a_video_d:  db 'VIDEO.BIN', 0
a_cxio:     db 'CXIO.BIN', 0

a_cxt:      dw 0
a_cart:     dw 0
a_bios:     dw 0
a_video:    dw a_video_d
mode:       db 0
skip:       db 0xFF            ; -s, 0xFF: not given
nolim:      db 0               ; 1: -n, 2: -l
flags:      db 0
card:       db 0
showf:      db 0
fd:         dw 0
vlen:       dw 0
zseg:       dw 0
tseg:       dw 0
cseg:       dw 0
vseg:       dw 0
xseg:       dw 0
xlen:       dw 0
farp:       dd 0
hdr:        times 256 db 0
            times 256 db 0
stack_top:
