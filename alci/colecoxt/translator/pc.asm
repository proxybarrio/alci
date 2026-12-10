; pc.asm: the PC side of the ColecoXT runtime that the translated code
; touches directly (PC build, NASM -DPC). Included at the end of
; rt_test.asm.
;
; The hardware itself (timer, keyboard, sound, display mode) is driven by
; the module CXIO.BIN, written in a88 (pc/cxio.a88). This file keeps only
; what runs on the Z80's stack and must not touch it: the shared bytes
; below, the controller and sound ports, and the way in and out.
;
; The loader: loads CXIO.BIN and calls its init, fills pc_params and the
; module's parameters, calls install and video, then far-calls pc_start.
; pc_start returns when Esc was pressed; the loader then calls restore.

; ---- bytes shared with the loader and with CXIO.BIN ---------------------
; (the layout is read by pc/cxio.a88 and by the loaders: keep it)
                align 2
pc_params:
pc_zseg:        dw 0      ; +0  Z80 address space (64 KB)
pc_tseg:        dw 0      ; +2  address table (64 KB)
pc_vseg:        dw 0      ; +4  video engine (0: none)
pc_mode:        db 0      ; +6  display mode 0-4 (video.asm)
pc_flags:       db 0      ; +7  bit 0: chain the old timer at 18.2 Hz (DOS)
                          ;     bit 1: sound on the Tandy/PCjr chip (port C0h)
                          ;     bit 2: no sound
pc_3d9:         db 0x30   ; +8  CGA palette byte for mode 0
pc_skip:        db 0      ; +9  frames skipped between two drawn (0-3)
pc_quit:        db 0      ; +10 set by the keyboard handler on Esc
pc_padmode:     db 1      ; +11 0 keypad, 1 joystick (port 80h / C0h written last)
pc_joy:         db 0x7F   ; +12 active low: bit 0 up, 1 right, 2 down, 3 left, 6 fire L
pc_key:         db 0x7F   ; +13 keypad code in bits 0-3, bit 6 fire R (active low)
pc_sqh:         dw 0      ; +14 sound queue: next place to write (0-63)
pc_sq:          times 64 db 0 ; +16 SN76489 bytes, played by CXIO.BIN at each frame
pc_ticks:       dd 0      ; +80 timer ticks during the game (CXIO.BIN)
pc_nmis:        dd 0      ; +84 frame interrupts the game took
pc_rend:        dd 0      ; +88 frames the runtime saw (drawn or skipped)
pc_owed:        db 0      ; +92 frame interrupts the game is behind (CXIO.BIN counts, at most 2)
pc_sync:        db 0      ; +93 frame interrupts kept for the game's next waits (option 8 of the
                          ;     video byte: the interrupt only where the game waits for it)
pc_synct:       db 0      ; +94 ticks since the game last took one at a wait
                db 0      ; +95
pc_sfm:         dw 0      ; +96 frame interrupts given (marks written)
pc_sfq:         times 8 db 0 ; +98 the sound queue's head at each of the last 8: CXIO.BIN
                          ;     plays one frame of the game's sound a tick

; ---- saved loader state ---------------------------------------------------
pc_lss:         dw 0
pc_lsp:         dw 0
pc_bp:          dw 0
pc_si:          dw 0

; ======================================================================
; pc_start (far call from the loader): every register but AX is given back
pc_start:
    push bx
    push cx
    push dx
    push bp
    push si
    push di
    push ds
    push es
    mov [cs:pc_lss], ss
    mov [cs:pc_lsp], sp
    cld
    mov byte [cs:pc_quit], 0
    xor ax, ax
    mov [cs:pc_ticks], ax
    mov [cs:pc_ticks+2], ax
    mov [cs:pc_nmis], ax
    mov [cs:pc_nmis+2], ax
    mov [cs:pc_rend], ax
    mov [cs:pc_rend+2], ax
    mov [cs:pc_owed], al
    ; the video engine: where the runtime finds it, where it comes back
    mov ax, [cs:pc_vseg]
    mov word [cs:rt_video], 0
    mov [cs:rt_video+2], ax
    test ax, ax
    jz .nv
    mov es, ax
    mov al, [cs:pc_mode]
    mov [es:4], al
    mov al, [cs:pc_skip]
    mov [es:5], al
    mov word [es:6], z80_scratch
    mov word [es:0x18], rt_render_back
    mov [es:0x1A], cs
.nv:
    ; the Z80 machine
    cli
    mov ax, [cs:pc_zseg]
    mov ds, ax
    mov ss, ax
    xor sp, sp
    mov es, [cs:pc_tseg]
    sti
    jmp start

; Esc (seen at a frame): back to the loader
pc_exit:
    cli
    mov ss, [cs:pc_lss]
    mov sp, [cs:pc_lsp]
    sti
    pop es
    pop ds
    pop di
    pop si
    pop bp
    pop dx
    pop cx
    pop bx
    retf

; SN76489 write (AL kept; return address in BP, no stack): into the queue
pc_sound:
    mov [cs:pc_si], si
    mov si, [cs:pc_sqh]
    mov [cs:pc_sq+si], al
    inc si
    and si, 63
    mov [cs:pc_sqh], si
    mov si, [cs:pc_si]
    jmp bp
