; ColecoXT runtime, TEST build.
; Hardware access goes out through real 8086 IN/OUT on the Coleco port
; numbers, so the test harness (Unicorn) can play the ColecoVision.
; The Alci build will replace these routines with CGA/speaker/keyboard code.
;
; The runtime corner (z80_scratch, 512 bytes outside the RAM copy and the
; VRAM): guard byte at 0, VDP state from 10h, range log from 40h, a cell
; buffer of the video engine at 1E0h.
;
; Contract for the rt_ routines called by translated code: entered by JMP
; with the return address in BP, they return with JMP BP and never touch
; the 8086 stack. The stack is the Z80 stack: some games read the free area
; below SP (a random seed, a RAM test) or a return address just popped, so
; the runtime leaves it exactly as the Z80 would. They keep all registers
; except AL when it returns a value, AH, SI and BP; flags as stated.
;
; Segments on entry (set by the loader/harness):
;   CS = this code, DS = SS = Z80 address space, ES = 64 KB address table

cpu 8086
bits 16
org 0
[map symbols game.map]

start:
    cld
    mov [cs:rt_tseg], es
    ; the address table (ES) is loaded by the loader from table.bin
    xor ax, ax          ; Z80 registers start at zero, like the reference
    xor bx, bx
    xor cx, cx
    xor dx, dx
    xor di, di          ; IX
    mov [cs:rt_iy], ax  ; IY
    mov sp, ax
    jmp z80_entry

; ---- flags without the stack ------------------------------------------
; LAHF/SAHF move S Z H P C; OF (where P/V lives after arithmetic) is
; written down with JNO and put back with an ADD that overflows or not.
%macro SAVEF 2                  ; %1 = byte for AH, %2 = byte for OF; flags kept
    lahf
    mov [cs:%1], ah
    mov byte [cs:%2], 0
    jno %%n
    mov byte [cs:%2], 1
%%n:
%endmacro
%macro RESTF 2                  ; flags = saved S Z H P C and OF
    cmp byte [cs:%2], 0
    je %%z
    mov ah, 0x7F
    add ah, 1                   ; OF = 1
    jmp short %%s
%%z:
    xor ah, ah                  ; OF = 0
%%s:
    mov ah, [cs:%1]
    sahf
%endmacro
%macro OFSAVE 1                 ; byte %1 = OF; flags kept
    mov byte [cs:%1], 0
    jno %%n
    mov byte [cs:%1], 1
%%n:
%endmacro
%macro SETOF_CX 0               ; OF = (CX != 0); S Z H P C from [rt_tah]
    jcxz %%z
    mov ah, 0x7F
    add ah, 1
    jmp short %%s
%%z:
    xor ah, ah
%%s:
    mov ah, [cs:rt_tah]
    sahf
%endmacro


; ---- TMS9918 video chip, emulated in the runtime ------------------------
; VRAM (16 KB) lives at DS:2000h-5FFFh, a range the ColecoVision leaves
; empty. Data port writes and reads are a few instructions, inline in the
; translated code. For the renderer the runtime keeps a log of VRAM ranges
; written since the last frame: a range is closed when the program sets a
; new address, so a byte written costs nothing extra.
VRAM equ 0x2000

; The hot state lives in DS (a free corner of the Z80 space, outside the
; RAM copy), so the data port path needs no segment prefix:
vdp_addr   equ z80_scratch+0x10 ; word: VRAM address, 0-3FFFh
vdp_lat_at equ z80_scratch+0x12 ; word: VRAM address when the first control byte came
vdp_ra_at  equ z80_scratch+0x14 ; word: VRAM address when a write address was set
vdp_lo     equ z80_scratch+0x16 ; first byte of a control pair
vdp_latch  equ z80_scratch+0x17 ; 1: a first control byte came...
vdp_ra     equ z80_scratch+0x18 ; read-ahead byte kept over a write-address set-up
; state shared with the video engine (it finds everything in DS):
vdp_status equ z80_scratch+0x1A ; bit 7: frame done
vdp_all    equ z80_scratch+0x1B ; 1: too many ranges logged, redraw everything
vdp_run    equ z80_scratch+0x1C ; word: start of the range being written
vdp_end    equ z80_scratch+0x1E ; word
vdp_nlog   equ z80_scratch+0x20 ; word: (unused, 0)
vdp_ri     equ z80_scratch+0x22 ; word: register number (low byte)
vdp_bp     equ z80_scratch+0x24 ; word
vdp_regs   equ z80_scratch+0x28 ; 8 bytes: VDP registers
vdp_cmap   equ z80_scratch+0x40 ; 256 bytes: 1 for each 64-byte chunk of VRAM written since the last frame drawn
rt_nmi_pending equ z80_scratch+0x19 ; bit 0: frame interrupt waiting, bit 1: frame to draw (polled at safe points)
; ...and it is still waiting only if no data access moved the address since.
; The read-ahead buffer always holds the byte just below the address, except
; right after a write address is set: no work on writes for either.

%macro VDP_W 0                  ; data port write: AL; uses SI; flags changed
    mov si, [vdp_addr]
    mov [si+VRAM], al
    inc si
    and si, 0x3FFF
    mov [vdp_addr], si
%endmacro
%macro VDP_R 0                  ; data port read into AL; uses SI; flags changed
    mov si, [vdp_addr]
    cmp si, [vdp_ra_at]
    jne %%ahead
    mov al, [vdp_ra]
    jmp short %%next
%%ahead:
    dec si
    and si, 0x3FFF
    mov al, [si+VRAM]
    inc si
%%next:
    inc si
    and si, 0x3FFF
    mov [vdp_addr], si
%endmacro
%macro VDP_S 0                  ; status port read into AL; flags changed
    mov al, [vdp_status]
    and byte [vdp_status], 0x1F
    mov byte [vdp_latch], 0
%endmacro
%macro VDP_C 0                  ; control port write: AL kept; uses SI AH; flags changed
    mov si, [vdp_addr]
    cmp byte [vdp_latch], 0
    je %%first
    cmp si, [vdp_lat_at]
    je %%second
%%first:                        ; (a data access in between resets the pairing)
    mov [vdp_lo], al
    mov [vdp_lat_at], si
    mov byte [vdp_latch], 1
    jmp %%done
%%second:
    mov byte [vdp_latch], 0
    test al, 0x80
    jnz %%reg
    ; new address: the range written since the last one is marked
    cmp si, [vdp_run]
    je %%logged
    mov word [cs:rt_lret], %%logged
    jmp rt_cmark
%%logged:
    ; the read-ahead byte as it stands now, kept for a write set-up
    mov si, [vdp_addr]
    cmp si, [vdp_ra_at]
    je %%rakept
    dec si
    and si, 0x3FFF
    mov ah, [si+VRAM]
    mov [vdp_ra], ah
%%rakept:
    mov ah, al
    and ah, 0x3F
    mov [vdp_addr+1], ah
    mov ah, [vdp_lo]
    mov [vdp_addr], ah
    mov si, [vdp_addr]
    test al, 0x40
    jz %%rd
    mov [vdp_ra_at], si         ; write set-up: the old read-ahead byte stays
    jmp short %%run
%%rd:                           ; read set-up: the chip fetches ahead
    mov word [vdp_ra_at], 0xFFFF
    inc si
    and si, 0x3FFF
    mov [vdp_addr], si
%%run:
    mov [vdp_run], si
    jmp %%done
%%reg:
    mov ah, al
    and ah, 7
    mov [vdp_ri], ah
    mov si, [vdp_ri]
    mov ah, [vdp_lo]
    mov [vdp_regs+si], ah
    ; the interrupt turned on while the frame flag is up: the chip's
    ; interrupt line rises now, and the Z80 takes the NMI
    cmp si, 1
    jne %%done
    test ah, 0x20
    jz %%done
    test byte [vdp_status], 0x80
    jz %%done
%ifdef PC
    or byte [rt_nmi_pending], 1 ; (on the PC the timer asks for the pictures)
%else
    or byte [rt_nmi_pending], 3
%endif
%%done:
%endmacro

%include "game.asm"

section .text

; ---- ports ------------------------------------------------------------
rt_vdp_ctrl_w:   VDP_C
                 jmp bp
%ifdef PC
; PC build: the ports are played by pc.asm (keyboard, speaker)
rt_snd_w:        jmp pc_sound
rt_keymode_w:    mov byte [cs:pc_padmode], 0
                 jmp bp
rt_joymode_w:    mov byte [cs:pc_padmode], 1
                 jmp bp
rt_pad1_r:       mov al, [cs:pc_key]
                 cmp byte [cs:pc_padmode], 0
                 je .k
                 mov al, [cs:pc_joy]
.k:              jmp bp
rt_pad2_r:       mov al, 0x7F
                 jmp bp
%macro P_KEYMODE 0
    mov byte [cs:pc_padmode], 0
%endmacro
%macro P_JOYMODE 0
    mov byte [cs:pc_padmode], 1
%endmacro
%macro P_SND 0
    mov [cs:pc_bp], bp
    mov bp, %%r
    jmp pc_sound
%%r: mov bp, [cs:pc_bp]
%endmacro
%macro P_PAD1 0
    mov al, [cs:pc_key]
    cmp byte [cs:pc_padmode], 0
    je %%k
    mov al, [cs:pc_joy]
%%k:
%endmacro
%macro P_PAD2 0
    mov al, 0x7F
%endmacro
%else
rt_snd_w:        out 0xFF, al
                 jmp bp
rt_keymode_w:    out 0x80, al
                 jmp bp
rt_joymode_w:    out 0xC0, al
                 jmp bp
rt_pad1_r:       in al, 0xFC
                 jmp bp
rt_pad2_r:       in al, 0xFF
                 jmp bp
%macro P_KEYMODE 0
    out 0x80, al
%endmacro
%macro P_JOYMODE 0
    out 0xC0, al
%endmacro
%macro P_SND 0
    out 0xFF, al
%endmacro
%macro P_PAD1 0
    in al, 0xFC
%endmacro
%macro P_PAD2 0
    in al, 0xFF
%endmacro
%endif

%macro OUT_CL 0                 ; AL to the Coleco port in CL; flags changed
    test cl, 0x80
    jz %%d0                     ; 00h-7Fh: nothing there
    test cl, 0x40
    jnz %%hi
    test cl, 0x20
    jz %%km
    test cl, 1
    jnz %%ctl
    VDP_W
    jmp %%d
%%ctl:
    mov [vdp_bp], bp
    VDP_C
    mov bp, [vdp_bp]
    jmp %%d
%%km:
    P_KEYMODE
    jmp short %%d
%%hi:
    test cl, 0x20
    jnz %%snd
    P_JOYMODE
    jmp short %%d
%%snd:
    P_SND
%%d0:
%%d:
%endmacro
%macro IN_CL 0                  ; AL = the Coleco port in CL; flags changed
    mov ah, cl
    and ah, 0xE0
    cmp ah, 0xA0
    jne %%n1
    test cl, 1
    jnz %%st
    VDP_R
    jmp %%d
%%st:
    VDP_S
    jmp %%d
%%n1:
    cmp ah, 0xE0
    jne %%ff
    test cl, 2
    jnz %%p2
    P_PAD1
    jmp short %%d
%%p2:
    P_PAD2
    jmp short %%d
%%ff:
    mov al, 0xFF
%%d:
%endmacro

rt_out_cl:                      ; OUT (C),A
    OUT_CL
    jmp bp
rt_in_cl:                       ; A = IN (C)
    IN_CL
    jmp bp

; OUTI: OUT (C),(HL); HL+1; B-1. Flags as on the real chip: S Z from B,
; C = carry of (byte + L after the increment), which some code relies on
rt_outi:
    mov [cs:rt_ta], al
    mov al, [bx]
    mov [cs:rt_tb], al
    OUT_CL
    lea bx, [bx+1]
    mov al, [cs:rt_tb]
    add al, bl
    mov al, [cs:rt_ta]          ; MOV, DEC keep CF
    dec ch
    jmp bp
rt_outi_vd:                     ; OUTI to the VDP data port (port known)
    mov ah, [bx]
    mov si, [vdp_addr]
    mov [si+VRAM], ah
    inc si
    and si, 0x3FFF
    mov [vdp_addr], si
    lea bx, [bx+1]
    add ah, bl                  ; C as the Z80 sets it
    dec ch                      ; S Z from B, C kept
    jmp bp
rt_otir:
    mov ah, cl
    and ah, 0xE1
    cmp ah, 0xA0
    jne rt_otir_slow
rt_otir_vd:
    mov si, [vdp_addr]          ; to the VDP data port
    mov [cs:rt_ocl], cl
    mov cl, ch
    xor ch, ch
    dec cx                      ; B=0 means 256
    and cx, 0xFF
    inc cx
    mov [cs:rt_odi], di
    mov di, si
    add di, cx
    cmp di, 0x4000
    ja .w                       ; would wrap inside VRAM: byte loop
    mov [cs:rt_oes], es
    mov di, ds
    mov es, di
    lea di, [si+VRAM]
    mov si, bx
    rep movsb                   ; CX=0 afterwards, so B=0
    mov ah, [si-1]
    mov bx, si
    sub di, VRAM
    and di, 0x3FFF
    mov [vdp_addr], di
    mov es, [cs:rt_oes]
    mov di, [cs:rt_odi]
    mov cl, [cs:rt_ocl]
    add ah, bl                  ; C as the Z80 sets it
    dec ch                      ; B is 0: Z=1 again, CF untouched
    inc ch
    jmp bp
.w: mov di, [cs:rt_odi]
    mov ch, cl
    mov cl, [cs:rt_ocl]
.f: mov ah, [bx]
    mov [si+VRAM], ah
    inc si
    and si, 0x3FFF
    lea bx, [bx+1]
    dec ch
    jnz .f
    mov [vdp_addr], si
    add ah, bl                  ; C as the Z80 sets it
    dec ch                      ; B is 0: Z=1 again, CF untouched
    inc ch
    jmp bp
rt_otir_slow:
    mov [cs:rt_ta], al
.l: mov al, [bx]
    mov [cs:rt_tb], al
    OUT_CL
    lea bx, [bx+1]
    dec ch
    jnz .l
    mov al, [cs:rt_tb]
    add al, bl
    mov al, [cs:rt_ta]
    dec ch                      ; B is 0: Z=1 again, CF untouched
    inc ch
    jmp bp

; INI: (HL) = IN (C); HL+1; B-1 -> S Z from B, C = carry of byte+(C+1)
rt_ini:
    mov [cs:rt_ta], al
    IN_CL
    mov [bx], al
    mov ah, cl
    inc ah
    add al, ah
    mov al, [cs:rt_ta]
    lea bx, [bx+1]
    dec ch
    jmp bp
; [vdp_run, SI) written: its 64-byte chunks marked in vdp_cmap (the video
; engine compares them with what is on screen); a range that wraps past
; 3FFFh means redraw everything. AX kept; uses SI; back to [rt_lret].
rt_cmark:
    mov [cs:rt_cax], ax
    mov ax, [vdp_run]
    cmp ax, si
    ja .all                     ; it wraps
    dec si
    shl si, 1
    shl si, 1
    mov ax, si
    mov al, ah
    mov ah, 0
    mov [cs:rt_clast], ax       ; its last chunk
    mov ax, [vdp_run]
    shl ax, 1
    shl ax, 1
    mov al, ah
    mov ah, 0
    mov si, ax                  ; its first
.l: mov byte [vdp_cmap+si], 1
    inc si
    cmp si, [cs:rt_clast]
    jbe .l
    mov ax, [cs:rt_cax]
    jmp [cs:rt_lret]
.all:
    mov byte [vdp_all], 1
    mov ax, [cs:rt_cax]
    jmp [cs:rt_lret]
rt_fill_vd:                     ; DE bytes of C to the VDP data port (DE=0: 65536)
    mov al, cl
    mov [cs:rt_fcx], cx
    mov si, [vdp_addr]
    test dx, dx
    jz .s
    mov cx, si
    add cx, dx
    jc .s
    cmp cx, 0x4000
    ja .s                       ; wraps inside VRAM
    mov [cs:rt_odi], di
    mov [cs:rt_oes], es
    mov di, ds
    mov es, di
    lea di, [si+VRAM]
    mov cx, dx
    rep stosb
    sub di, VRAM
    and di, 0x3FFF
    mov [vdp_addr], di
    mov es, [cs:rt_oes]
    mov di, [cs:rt_odi]
    xor dx, dx
    mov cx, [cs:rt_fcx]
    jmp bp
.s: VDP_W
    dec dx
    jnz .s
    mov cx, [cs:rt_fcx]
    jmp bp
rt_vwb_de:                      ; PUSH AF, address DE for a write, POP AF,
    lahf                        ; OUT (data),A: a byte to VRAM at DE
    xchg al, ah
    push ax                     ; (PUSH AF writes below the Z80 SP)
    pop ax
    mov [cs:rt_fraw], al
    xchg al, ah                 ; AL = A, AH = the F byte, as POP AF leaves them
    mov [cs:rt_vax], ax
    cmp byte [vdp_latch], 0     ; the usual case, done here: no byte pending
    jne .slow                   ; in the latch, D a write address (not a
    test dh, 0x80               ; register)
    jnz .slow
    mov si, [vdp_addr]          ; (the pair is complete: vdp_lo and vdp_lat_at
    cmp si, [vdp_run]           ; are not needed) the range written is marked
    je .lg
    mov word [cs:rt_lret], .lg0
    jmp rt_cmark
.lg0:
    mov si, [vdp_addr]
.lg:
    cmp si, [vdp_ra_at]         ; the read-ahead byte as it stands now
    je .rak
    dec si
    and si, 0x3FFF
    mov ah, [si+VRAM]
    mov [vdp_ra], ah
.rak:
    mov si, dx
    and si, 0x3FFF              ; the new address, for a write
    mov [vdp_ra_at], si
    mov ax, [cs:rt_vax]
    mov [si+VRAM], al           ; and the byte
    inc si
    and si, 0x3FFF
    mov [vdp_addr], si
    mov [vdp_run], si           ; its chunk marked now: the range is closed
    mov ax, dx
    shl ax, 1
    shl ax, 1
    mov al, ah
    mov ah, 0
    mov si, ax
    mov byte [vdp_cmap+si], 1
    mov ax, [cs:rt_vax]
    or si, si                   ; OF = 0, then S Z H P C from the F byte
    sahf
    jmp bp
.slow:
    mov al, dl
    VDP_C
    mov al, dh
    or al, 0x40
    VDP_C
    mov ax, [cs:rt_vax]
    VDP_W
    or si, si
    sahf
    jmp bp
; LD A,E / OUT (ctl),A / LD A,D / OUT (ctl),A (or with L and H): a VRAM
; address set in one call; A = the second byte after it; flags kept
rt_vset_hl:
    mov ax, bx
    jmp short rt_vset
rt_vset_de:
    mov ax, dx
rt_vset:
    pushf
    cmp byte [vdp_latch], 0     ; the usual case, done here: no byte pending
    jne .slow                   ; in the latch, an address (not a register)
    test ah, 0x80
    jnz .slow
    mov [cs:rt_vax], ax
    mov si, [vdp_addr]          ; (a complete pair: vdp_lo, vdp_lat_at not needed)
    cmp si, [vdp_run]           ; second byte: the range written is marked
    je .lg
    mov word [cs:rt_lret], .lg0
    jmp rt_cmark
.lg0:
    mov si, [vdp_addr]
.lg:
    cmp si, [vdp_ra_at]         ; the read-ahead byte as it stands now
    je .rak
    dec si
    and si, 0x3FFF
    mov al, [si+VRAM]
    mov [vdp_ra], al
.rak:
    mov si, [cs:rt_vax]
    mov ax, si
    and si, 0x3FFF
    test ah, 0x40
    jz .rd
    mov [vdp_ra_at], si         ; write set-up: the old read-ahead byte stays
    jmp short .run
.rd:                            ; read set-up: the chip fetches ahead
    mov word [vdp_ra_at], 0xFFFF
    inc si
    and si, 0x3FFF
.run:
    mov [vdp_addr], si
    mov [vdp_run], si
    mov al, ah
    popf
    jmp bp
.slow:
    mov [cs:rt_vax], ax
    VDP_C
    mov al, [cs:rt_vax+1]
    VDP_C
    popf
    jmp bp
rt_inir_vd:                    ; INIR from the VDP data port
    mov [cs:rt_ta], al
    mov [cs:rt_ocl], cl
    mov cl, ch
    xor ch, ch
    dec cx                      ; B=0 means 256
    and cx, 0xFF
    inc cx
    mov si, [vdp_addr]
    cmp si, [vdp_ra_at]
    je .s                       ; the first byte is the read-ahead latch
    test si, si
    jz .s
    mov [cs:rt_odi], di
    mov di, si
    add di, cx
    cmp di, 0x4001
    ja .s0                      ; wraps inside VRAM
    and di, 0x3FFF
    mov [vdp_addr], di
    mov [cs:rt_oes], es
    mov di, ds
    mov es, di
    mov di, bx
    add si, VRAM-1
    rep movsb                   ; byte k is VRAM[addr-1+k]
    mov bx, di
    mov es, [cs:rt_oes]
    mov di, [cs:rt_odi]
    jmp .t
.s0: mov di, [cs:rt_odi]
.s: mov ch, cl
.l: VDP_R
    mov [bx], al
    lea bx, [bx+1]
    dec ch
    jnz .l
.t: mov cl, [cs:rt_ocl]
    mov ah, cl
    inc ah
    mov al, [bx-1]
    add al, ah
    mov al, [cs:rt_ta]
    dec ch
    inc ch
    jmp bp
rt_inir:
    mov [cs:rt_ta], al
.l: IN_CL
    mov [bx], al
    lea bx, [bx+1]
    dec ch
    jnz .l
    mov ah, cl
    inc ah
    add al, ah
    mov al, [cs:rt_ta]
    dec ch
    inc ch
    jmp bp

; RLD / RRD: rotate BCD digits between A and (HL); S Z P from A, C kept
rt_rld:
    mov byte [cs:rt_tc], 0
    adc byte [cs:rt_tc], 0      ; rt_tc = C on entry
    mov [cs:rt_tcx], cx
    mov ah, [bx]
    mov cl, 4
    mov ch, ah
    shr ch, cl                  ; old (HL) high nibble
    shl ah, cl                  ; old (HL) low nibble moves up
    mov cl, al
    and cl, 0x0F
    or ah, cl
    mov [bx], ah
    and al, 0xF0
    or al, ch
    mov cx, [cs:rt_tcx]
    jmp rt_szp_keep_c
rt_rrd:
    mov byte [cs:rt_tc], 0
    adc byte [cs:rt_tc], 0
    mov [cs:rt_tcx], cx
    mov ah, [bx]
    mov ch, ah
    and ch, 0x0F                ; old (HL) low nibble goes to A
    mov cl, 4
    shr ah, cl
    mov [cs:rt_tb], al
    shl byte [cs:rt_tb], cl     ; A low nibble becomes (HL) high nibble
    or ah, [cs:rt_tb]
    mov [bx], ah
    and al, 0xF0
    or al, ch
    mov cx, [cs:rt_tcx]
rt_szp_keep_c:                  ; S Z P from A, C = rt_tc
    cmp byte [cs:rt_tc], 0
    je .nc
    test al, al
    stc
    jmp bp
.nc:
    test al, al
    jmp bp

; CPI / CPD: compare A with (HL), HL+-1, BC-1; S Z H from the compare,
; C kept, P/V = (BC != 0) in OF
rt_cpi:
    lahf
    mov [cs:rt_tc], ah
    mov ah, [bx]
    lea bx, [bx+1]
    jmp rt_cp_common
rt_cpd:
    lahf
    mov [cs:rt_tc], ah
    mov ah, [bx]
    lea bx, [bx-1]
rt_cp_common:
    mov si, cx
    lea cx, [si-1]
    cmp al, ah
    lahf
    and ah, 0xFE
    mov [cs:rt_tah], ah
    mov ah, [cs:rt_tc]
    and ah, 1
    or [cs:rt_tah], ah
    SETOF_CX
    jmp bp

; CPIR: search A in (HL) for BC bytes; HL, BC advance as on the Z80.
; S Z H of the last compare, C kept, P/V = (BC != 0)
rt_cpir:
    lahf
    mov [cs:rt_tc], ah
.l: mov ah, [bx]
    lea bx, [bx+1]
    mov si, cx
    lea cx, [si-1]
    cmp al, ah
    je .done
    jcxz .done
    jmp .l
.done:
    cmp al, ah
    lahf
    and ah, 0xFE
    mov [cs:rt_tah], ah
    mov ah, [cs:rt_tc]
    and ah, 1
    or [cs:rt_tah], ah
    SETOF_CX
    jmp bp

; P/V answers "is BC not zero" (LDI, CPI...): OF; other flags kept
rt_set_of_bc:
    lahf
    mov [cs:rt_tah], ah
    SETOF_CX
    jmp bp

; flags after LD A,I / LD A,R: S Z P from A, P/V = IFF2 in OF, C kept, H=0
rt_ld_a_r:
%ifdef PC
    mov al, 0                   ; R: the low byte of the PIT counter
    out 0x43, al
    in al, 0x40
    mov ah, al
    in al, 0x40
    mov al, ah
%else
    in al, 0x5F                 ; test build: the harness supplies R
%endif
rt_iff_flags:
    lahf
    and ah, 1
    mov [cs:rt_tc], ah
    test al, al
    lahf
    and ah, 0xC4
    or ah, [cs:rt_tc]
    mov [cs:rt_tah], ah
    test byte [cs:rt_iff], 1
    jz .z
    mov ah, 0x7F
    add ah, 1
    jmp short .s
.z: xor ah, ah
.s: mov ah, [cs:rt_tah]
    sahf
    jmp bp

; RAM mirrors: the 1 KB of RAM repeats over 6000h-7FFFh; the translated
; program keeps one copy at z80_ram_base
rt_canon_si:                    ; (CALL, interpreter only) SI = canonical SI; uses BP, flags
    mov bp, si
    and bp, 0xE000
    cmp bp, 0x6000
    jne .x
    sub si, z80_ram_base
    and si, 0x03FF
    add si, z80_ram_base
.x: ret

rt_canon_sp:                    ; LD SP,rr: SP = SI moved into the RAM copy; flags kept
    mov [cs:rt_spret], bp
    SAVEF rt_sv_ah, rt_sv_of
    lea si, [si-1]              ; a stack top: the first push goes one byte below
    mov bp, si
    and bp, 0xE000
    cmp bp, 0x6000
    jne .x
    sub si, z80_ram_base
    and si, 0x03FF
    add si, z80_ram_base
.x: lea si, [si+1]
    RESTF rt_sv_ah, rt_sv_of
    mov sp, si
    jmp word [cs:rt_spret]

; A safe point saw rt_nmi_pending set: SI = Z80 address to resume at,
; flags = Z80 flags. Draw the frame if one is due, then take the frame
; interrupt if it is waiting, else carry on at SI.
rt_take_nmi:
    SAVEF rt_nm_ah, rt_nm_of
    test byte [rt_nmi_pending], 2
    jz .nmi
    mov bp, .nmi
    jmp rt_render
.nmi:
    test byte [rt_nmi_pending], 1
    jz .resume
%ifdef PC
%ifdef FRAMEFLAG
    ; the game has not yet taken the last frame (its flag still up): this
    ; interrupt kept for its next wait, as one frame of the game is one
    ; interrupt on the console (given now when too many are kept)
    test byte [FRAMEFLAG], FRAMEBIT
    jz .give
    push ax                     ; (only while the game is in its frame loop:
    mov ax, [cs:pc_ticks]       ; its wait seen in the last few ticks)
    sub ax, [cs:rt_wseen]
    cmp ax, 4
    pop ax
    ja .give
    cmp byte [cs:rt_fcredit], 3
    jae .give
    inc byte [cs:rt_fcredit]
    and byte [rt_nmi_pending], 0xFE
    jmp .resume
.give:
%endif
    push ax                     ; the sound written so far ends a frame of it
    push si
    mov si, [cs:pc_sfm]
    and si, 7
    mov al, [cs:pc_sqh]
    mov [cs:pc_sfq+si], al
    inc word [cs:pc_sfm]
    pop si
    pop ax
    and byte [rt_nmi_pending], 0xFC ; a drawing asked by a tick that came while
                                ; drawing waits for the next tick: when the game
                                ; is slow, one drawing per frame of the game
%else
    and byte [rt_nmi_pending], 0xFE
%endif
%ifdef PC
    add word [cs:pc_nmis], 1    ; frames the game saw (speed counter)
    adc word [cs:pc_nmis+2], 0
%endif
    RESTF rt_nm_ah, rt_nm_of
    push si                     ; the Z80 pushes PC
    jmp z80_nmi
.resume:
    RESTF rt_nm_ah, rt_nm_of
rt_resume:                      ; back to the same Z80 instruction
    mov bp, si
    jmp word [es:bp+si]

; the head of a waiting loop: SI = its Z80 address, BP = the code after
; this check; the frame interrupt if one waits. With FRAMEFLAG (the RAM flag
; the frame interrupt sets and this loop waits for), interrupts kept while
; the flag was up, and with OWEDWAIT ticks lost while the game was busy, are
; given here once the flag is down. (Owed interrupts given here without the
; flag check raised the count of interrupts, not the game's real speed.)
rt_wait_poll:
    mov [cs:rt_pax], ax
%ifdef PC
%ifdef FRAMEFLAG
    mov ax, [cs:pc_ticks]
    mov [cs:rt_wseen], ax
%endif
%endif
    lahf                        ; (carry, zero and sign kept)
    cmp byte [rt_nmi_pending], 0
    je .idle
    sahf
    mov ax, [cs:rt_pax]
    jmp rt_take_nmi
.idle:
%ifdef PC
%ifdef FRAMEFLAG
    cmp byte [cs:rt_fcredit], 0 ; a frame interrupt kept for this wait
    je .nk
    test byte [FRAMEFLAG], FRAMEBIT ; (once the game has taken the last one)
    jnz .nk
    test byte [vdp_regs+1], 0x20
    jz .nk
    dec byte [cs:rt_fcredit]
.kg:or byte [rt_nmi_pending], 1
    sahf
    mov ax, [cs:rt_pax]
    jmp rt_take_nmi
.nk:
%ifdef OWEDWAIT
    cmp byte [cs:pc_owed], 0    ; ticks lost while it was busy: given now
    je .no
    test byte [FRAMEFLAG], FRAMEBIT
    jnz .no
    test byte [vdp_regs+1], 0x20
    jz .no
    push ax                     ; (one a tick at most: the catch-up spread out,
    mov ax, [cs:pc_ticks]       ; for an even motion)
    cmp ax, [cs:rt_owlast]
    mov [cs:rt_owlast], ax
    pop ax
    je .no
    dec byte [cs:pc_owed]
    jmp .kg
.no:
%endif
%endif
    cmp byte [cs:pc_sync], 0    ; an interrupt kept for this wait
    je .back
    dec byte [cs:pc_sync]
    mov byte [cs:pc_synct], 0
    or byte [rt_nmi_pending], 1
    sahf
    mov ax, [cs:rt_pax]
    jmp rt_take_nmi
.back:
%endif
    sahf
    mov ax, [cs:rt_pax]
    jmp bp

; HALT: SI = Z80 address after it; wait for the frame interrupt, drawing
; frames meanwhile (the interrupt may be off for a while)
rt_halt_wait:
    SAVEF rt_nm_ah, rt_nm_of
.w: cmp byte [rt_nmi_pending], 0
%ifdef PC
    jne .g
    cmp byte [cs:pc_sync], 0    ; an interrupt kept for this wait
    je .o
    dec byte [cs:pc_sync]
    mov byte [cs:pc_synct], 0
    or byte [rt_nmi_pending], 1
    jmp .g
.o: cmp byte [cs:pc_owed], 0    ; behind the 60 Hz clock: the next frame
    je .h                       ; interrupt now, without waiting for a tick
    test byte [vdp_regs+1], 0x20
    jz .h
    dec byte [cs:pc_owed]
    or byte [rt_nmi_pending], 1
    jmp .g
.h: hlt                         ; until the next interrupt
    jmp .w
.g:
%else
    je .w
%endif
    test byte [rt_nmi_pending], 2
    jz .n
    mov bp, .n
    jmp rt_render
.n: test byte [rt_nmi_pending], 1
    jz .w
%ifdef PC
    and byte [rt_nmi_pending], 0xFC ; (as in rt_take_nmi)
%else
    and byte [rt_nmi_pending], 0xFE
%endif
%ifdef PC
    add word [cs:pc_nmis], 1    ; frames the game saw (speed counter)
    adc word [cs:pc_nmis+2], 0
%endif
    RESTF rt_nm_ah, rt_nm_of
    push si
    jmp z80_nmi

; draw the frame (BP = return): the video engine runs on a stack of its own,
; with every Z80 register kept; flags are not kept (callers saved them)
rt_render:
%ifdef PC
    cmp byte [cs:pc_quit], 0
    jne pc_exit                 ; Esc: back to the loader
    add word [cs:pc_rend], 1    ; frame flags seen (speed counter)
    adc word [cs:pc_rend+2], 0
%endif
    and byte [rt_nmi_pending], 0xFD
    cmp word [cs:rt_video+2], 0
    je rt_render_ret            ; no video engine loaded (CPU-only tests)
    mov [cs:rt_rbp], bp
    mov [cs:rt_rsp], sp
    mov bp, cs
    mov ss, bp
    mov sp, rt_rstack_top
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push es
    jmp far [cs:rt_video]       ; the engine comes back with a far jump to rt_render_back
rt_render_back:
    pop es
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    mov bp, ds
    mov ss, bp
    mov sp, [cs:rt_rsp]
    mov bp, [cs:rt_rbp]
rt_render_done:
rt_render_ret:
    jmp bp

%include "interp.asm"
%ifdef PC
%include "pc.asm"
%endif

rt_alt_a:       db 0
rt_alt_f:       db 0
rt_fsave:       db 0
rt_fnew:        db 0
rt_fof:         db 0      ; OF kept by a flag wrapper
rt_cv_ah:       db 0      ; RAM-copy address fix in translated code
rt_cv_of:       db 0
rt_tsa:         db 0      ; A around OUT (C),r / IN r,(C)
rt_fraw:        db 0      ; F byte as last popped by POP AF
rt_vax:         dw 0      ; AX in rt_vwb_de
rt_ta:          db 0      ; runtime scratch
rt_tb:          db 0
rt_tc:          db 0
rt_tah:         db 0
rt_sv_ah:       db 0
rt_sv_of:       db 0
rt_nm_ah:       db 0      ; flags while taking the frame interrupt
rt_nm_of:       db 0
rt_cs_ah:       db 0      ; conflict stubs
rt_cs_of:       db 0
                align 2
rt_alt_bc:      dw 0
rt_alt_de:      dw 0
rt_alt_hl:      dw 0
rt_iy:          dw 0      ; Z80 IY
rt_tseg:        dw 0      ; segment of the address table
rt_tmpw:        dw 0
rt_tcx:         dw 0
rt_ocl: db 0
rt_lret: dw 0
rt_cax: dw 0
rt_wbp: dw 0
rt_wfl: db 0
rt_wsi: dw 0
rt_fcredit: db 0
rt_wseen: dw 0
rt_owlast: dw 0
rt_clast: dw 0
rt_pax: dw 0                    ; AX around a poll where flags are live
rt_fcx: dw 0
rt_odi: dw 0
rt_oes: dw 0
rt_cxs:         dw 0      ; CX in the table-slot stubs
rt_spret:       dw 0      ; return address of rt_canon_sp
rt_hlsave:      dw 0      ; HL around a block instruction on the RAM copy
rt_i:           db 0      ; Z80 I register
rt_iff:         db 0      ; interrupt enable (EI/DI), read back as IFF2
                align 2
rt_video:       dd 0      ; video engine frame entry (far), set by the loader; the
                          ; engine jumps back to rt_render_back (no far call: no stack)
rt_rsp:         dw 0
rt_rbp:         dw 0
rt_rstack:      times 128 dw 0  ; stack for the video engine
rt_rstack_top:
                align 2

