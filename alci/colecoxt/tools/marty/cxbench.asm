; cxbench.asm: an 8 KB stand-in BIOS for MartyPC that runs a ColecoXT game
; and measures its speed on the emulated PC (no DOS, no disk).
; nasm -f bin -o CXBENCH.ROM cxbench.asm  (mapped at F000:E000)
;
; mkbench.py puts at C000:0000 a payload ROM: 'CXB1', block count, tick
; limit, entry offsets, then blocks (destination segment, source paragraph
; from C000h, paragraphs). This ROM copies the blocks to RAM (the job of
; the loader), lets CXIO.BIN take the machine, runs the game for the given
; number of 60 Hz ticks with a scripted controller (like the reference
; model: '1' on the keypad now and then, a random joystick), then writes to
; the debug port E9h: "CXB ticks <t> nmis <n> rend <r>" (hex) and halts.

cpu 8086
org 0xE000

PAY     equ 0xC000
VARS    equ 0x0050          ; RAM for this ROM's variables
; payload header (at PAY:0)
H_NBLK  equ 4
H_LIMIT equ 6               ; ticks
H_FLIMIT equ 20             ; or frames of the game (0: none)
H_SEED  equ 22              ; seed of the scripted joystick (0: ACE1h)
H_PSEG  equ 8               ; code segment of the game, pc_start, pc_params
H_PSTART equ 10
H_PPAR  equ 12
H_XSEG  equ 14              ; CXIO.BIN segment
H_ZSEG  equ 16
H_SCR   equ 18
H_BLK   equ 32              ; blocks: dseg, srcpara, paras
; variables (VARS:0)
V_OLD8  equ 0
V_TICKS equ 4
V_LFSR  equ 6
V_JOY   equ 8
V_FAR   equ 10
V_LAST  equ 14

start:
    cli
    cld
    xor ax, ax
    mov ss, ax
    mov sp, 0x0400
    ; every vector: EOI and IRET; INT 10h: the few video calls of CXIO.BIN
    mov es, ax
    xor di, di
    mov cx, 256
.v: mov ax, dflt
    stosw
    mov ax, cs
    stosw
    loop .v
    mov word [es:0x10*4], int10
    ; 8259: edge, single, ICW4; vectors 08h; 8086 mode; IRQ 0 and 1 only
    mov al, 0x13
    out 0x20, al
    mov al, 0x08
    out 0x21, al
    mov al, 0x09
    out 0x21, al
    mov al, 0xFC
    out 0x21, al
    ; 8255 (XT): keyboard enabled, speaker off
    mov al, 0x99
    out 0x63, al
    mov al, 0x4C
    out 0x61, al
    ; timer channel 0 at 18.2 Hz until CXIO.BIN takes it
    mov al, 0x36
    out 0x43, al
    xor al, al
    out 0x40, al
    out 0x40, al
    ; the blocks, paragraph by paragraph
    mov ax, PAY
    mov ds, ax
    mov cx, [H_NBLK]
    mov si, H_BLK
.b: push cx
    push si
    mov es, [si]            ; destination
    mov dx, [si+4]          ; paragraphs
    mov ax, [si+2]
    add ax, PAY
    mov bp, ax              ; source segment
.p: push ds
    mov ds, bp
    xor si, si
    xor di, di
    mov cx, 8
    rep movsw
    pop ds
    inc bp
    mov ax, es
    inc ax
    mov es, ax
    dec dx
    jnz .p
    pop si
    pop cx
    add si, 6
    loop .b
    ; variables
    mov ax, VARS
    mov es, ax
    xor ax, ax
    mov [es:V_TICKS], ax
    mov ax, [H_SEED]
    test ax, ax
    jnz .sd
    mov ax, 0xACE1
.sd:mov [es:V_LFSR], ax
    mov byte [es:V_JOY], 0x7F
    ; CXIO.BIN: install (3), video (12)
    mov ax, [H_XSEG]
    mov [es:V_FAR+2], ax
    mov word [es:V_FAR], 3
    push es
    call far [es:V_FAR]
    pop es
    mov ax, PAY
    mov ds, ax
    mov word [es:V_FAR], 12
    push es
    call far [es:V_FAR]
    pop es
    mov ax, PAY
    mov ds, ax
    ; our tick counter and controller script before CXIO.BIN's handler,
    ; which moves to vector 60h
    cli
    push ds
    xor ax, ax
    mov ds, ax
    mov ax, [8*4]
    mov [0x60*4], ax
    mov ax, [8*4+2]
    mov [0x60*4+2], ax
    mov word [8*4], tick
    mov [8*4+2], cs
    pop ds
    sti
    ; the game: far call pc_start
    mov ax, [H_PSEG]
    mov [es:V_FAR+2], ax
    mov ax, [H_PSTART]
    mov [es:V_FAR], ax
    push es
    call far [es:V_FAR]
    pop es
    ; results on port E9h
    cli
    mov ax, PAY
    mov ds, ax
    mov bx, [H_PPAR]
    mov ds, [H_PSEG]
    mov si, msg
    call puts
    mov ax, [bx+82]
    call hex4
    mov ax, [bx+80]
    call hex4
    mov si, msg2
    call puts
    mov ax, [bx+86]
    call hex4
    mov ax, [bx+84]
    call hex4
    mov si, msg3
    call puts
    mov ax, [bx+90]
    call hex4
    mov ax, [bx+88]
    call hex4
    mov ax, 0x4000              ; the video engine (mkbench puts it there)
    mov ds, ax
    mov si, msg4
    call puts
    mov ax, [0x22]
    call hex4
    mov ax, [0x20]
    call hex4
    mov si, msg5
    call puts
    mov ax, [0x26]
    call hex4
    mov ax, [0x24]
    call hex4
    mov si, msg6
    call puts
    mov ax, [0x2A]
    call hex4
    mov al, 10
    out 0xE9, al
.h: cli
    hlt
    jmp .h

puts:                       ; CS:SI, 0-terminated
.l: mov al, [cs:si]
    test al, al
    jz .e
    out 0xE9, al
    inc si
    jmp .l
.e: ret
hex4:                       ; AX
    mov cx, 4
.d: rol ax, 1
    rol ax, 1
    rol ax, 1
    rol ax, 1
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .o
    add al, 7
.o: out 0xE9, al
    pop ax
    loop .d
    ret
msg:  db 'CXB ticks ', 0
msg2: db ' nmis ', 0
msg4: db ' cells ', 0
msg5: db ' lines ', 0
msg6: db ' drawn ', 0
msg3: db ' rend ', 0

; IRQ 0 first comes here: count, script the controller, stop at the limit,
; then on to CXIO.BIN's handler
tick:
    push ax
    push bx
    push ds
    push es
    mov ax, VARS
    mov es, ax
    inc word [es:V_TICKS]
    mov ax, PAY
    mov ds, ax
    mov bx, [H_PPAR]
    cmp word [H_FLIMIT], 0
    je .t
    push ds
    mov ds, [H_PSEG]
    mov ax, [bx+84]             ; frame interrupts taken
    pop ds
    cmp ax, [H_FLIMIT]
    jae .stop
.t: mov ax, [es:V_TICKS]
    cmp ax, [H_LIMIT]
    jb .run
.stop:
    push ds
    mov ds, [H_PSEG]
    mov byte [bx+10], 1     ; quit
    pop ds
    push ds
    mov ax, [H_ZSEG]
    mov bx, [H_SCR]
    mov ds, ax
    or byte [bx+0x19], 2
    pop ds
    jmp .chain
.run:
    ; the game's frame: frame interrupts taken (or frames seen)
    push ds
    mov ds, [H_PSEG]
    mov ax, [bx+84]
    test ax, ax
    jnz .f
    mov ax, [bx+88]
.f: cmp ax, [es:V_LAST]
    je .same
    mov [es:V_LAST], ax
    ; keypad: '1' for frames 200-219 of every 300
    push ax
    push dx
    xor dx, dx
    push cx
    mov cx, 300
    div cx
    pop cx
    mov al, 0x7F
    cmp dx, 200
    jb .k
    cmp dx, 220
    jae .k
    mov al, 0x7D
.k: mov [bx+13], al
    pop dx
    pop ax
    ; joystick: a new random direction (or none) and fire every 12 frames
    push dx
    xor dx, dx
    push cx
    mov cx, 12
    div cx
    pop cx
    test dx, dx
    pop dx
    jnz .j
    mov ax, [es:V_LFSR]     ; 16-bit Galois LFSR
    shr ax, 1
    jnc .nl
    xor ax, 0xB400
.nl: mov [es:V_LFSR], ax
    mov ah, 0x7F
    test al, 8
    jz .nf
    and ah, 0xBF            ; fire
.nf: and al, 7
    cmp al, 4
    jae .nd                 ; no direction
    push cx
    mov cl, al
    mov al, 1
    shl al, cl
    pop cx
    not al
    and ah, al
.nd: mov [bx+12], ah
.j:
.same:
    pop ds
.chain:
    pop es
    pop ds
    pop bx
    pop ax
    int 0x60                ; CXIO.BIN's handler (it sends the EOI)
    iret

dflt:
    push ax
    mov al, 0x20
    out 0x20, al
    pop ax
    iret

; INT 10h: AH=0 mode 3, 4, 6 (CGA); AX=1A00h and AH=12h answer "no VGA/EGA"
int10:
    test ah, ah
    jnz .x
    push ax
    push bx
    push cx
    push dx
    push si
    push ds
    push es
    and al, 0x7F
    mov bx, crtc_gfx
    mov ah, 0x0A            ; mode 4: 320x200, colour
    mov ch, 0x30
    cmp al, 4
    je .set
    mov ah, 0x1E            ; mode 6: 640x200
    mov ch, 0x3F
    cmp al, 6
    je .set
    mov bx, crtc_txt
    mov ah, 0x29            ; mode 3: 80x25 text
    mov ch, 0x30
.set:
    mov dx, 0x3D8
    mov al, ah
    and al, 0xF7            ; video off while setting up
    out dx, al
    mov dx, 0x3D4
    xor cl, cl
.c: mov al, cl
    out dx, al
    inc dx
    mov al, [cs:bx]
    out dx, al
    dec dx
    inc bx
    inc cl
    cmp cl, 16
    jb .c
    mov dx, 0x3D9
    mov al, ch
    out dx, al
    push ax
    mov ax, 0xB800
    mov es, ax
    xor di, di
    mov cx, 0x2000
    xor ax, ax
    rep stosw
    pop ax
    mov dx, 0x3D8
    mov al, ah
    out dx, al
    pop es
    pop ds
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
.x: iret
crtc_gfx: db 0x38, 0x28, 0x2D, 0x0A, 0x7F, 0x06, 0x64, 0x70, 0x02, 0x01, 0x06, 0x07, 0, 0, 0, 0
crtc_txt: db 0x71, 0x50, 0x5A, 0x0A, 0x1F, 0x06, 0x19, 0x1C, 0x02, 0x07, 0x06, 0x07, 0, 0, 0, 0

    times 0x1FF0 - ($ - $$) db 0xFF
reset:
    jmp 0xF000:start
    times 0x2000 - ($ - $$) db 0xFF
