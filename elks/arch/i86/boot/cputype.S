// CPU and maths coprocessor detection (rewritten for ALCI, F1)
// XT vs AT BIOS system capabilities (sys_caps) auto-detection by kernel
// Note: enables, then disables interrupts when called

/*
! Probe for the CPU
! These information is taken from "PC intern 3.0", Data Becker Verlag, 1992
! and from the Linux-Kernel, arch/i386/kernel/head.S
!
*/
getcpu:
	mov	$SETUPSEG,%ax   // setup code segment
	mov	%ax,%ds
	pushf                   // check for 8088/8086/V20/V30/80188/80186
	xor	%ax,%ax
	push	%ax
	popf
	pushf
	pop	%ax
	popf
	and	$0xf000,%ax
	cmp	$0xf000,%ax
	je	is8086
	mov	$0x7000,%ax     // check for 80286
	pushf
	push	%ax
	popf
	pushf
	pop	%ax
	popf
	and	$0x7000,%ax
	je	is80286
	pushf			// check for 32-bit CPU (80386+)
	pushf
	pop	%bx             // old FLAGS -> BX
	mov	%bx,%ax
	xor	$0x70,%ah       // try changing b14 (NT) or b13:b12 (IOPL)
	push	%ax
	popf
	pushf
	pop	%ax             // new FLAGS -> AX
	popf
	xor	%ah,%bh
	xor	%ax,%ax
	and	$0x70,%bh       // 32-bit CPU if we changed NT or IOPL
	je	not_32bit
// (ALCI, F1) 386, 486 or Pentium and later: EFLAGS AC (bit 18) can be
// changed from the 486, ID (bit 21) when CPUID exists
	mov	$0x0004,%dx     // AC: bit 18 = 0x0004 in the high word
	call	eflag_toggles
	mov	$7,%cl          // 80386
	jz	cpu_store
	mov	$0x0020,%dx     // ID: bit 21
	call	eflag_toggles
	mov	$8,%cl          // 80486 without CPUID
	jz	cpu_store
	.byte	0x66,0xb8       // mov $1,%eax
	.long	1
	.byte	0x0f,0xa2       // cpuid
	and	$0x0f,%ah       // family
	mov	$8,%cl
	cmp	$4,%ah
	jbe	cpu_store       // 486 with CPUID
	mov	$9,%cl          // Pentium
	cmp	$5,%ah
	je	cpu_store
	mov	$10,%cl         // Pentium Pro and later
	jmp	cpu_store

not_32bit:			// Unknown CPU
	mov	$255,%cl
	jmp	cpu_store

// (ALCI, F1) Intel and NEC told apart by AAD with a base other than 10:
// Intel uses the base, NEC always 10. The old test, a REP LODSB
// interrupted or not, needed interrupts on and called every 8088 a V20.
is8086:
	mov	$0xff,%al
	mov	$0x21,%cl	// 80188/86 uses only the five lower
	shr	%cl,%al		// bits of cl to determine the number
	jnz	is80186		// of shifts.
	mov	$0x0101,%ax
	.byte	0xd5,0x10       // aad $16: Intel AL = 0x11, NEC AL = 0x0b
	cmp	$0x11,%al
	jne	isv30
	call	queue
	jz	is8088
	mov	$1,%cl
	jmp	cpu_store
is8088:	xor	%cl,%cl
	jmp	cpu_store
is80186:call	queue
	jz	is80188
	mov	$5,%cl
	jmp	cpu_store
is80188:mov	$4,%cl
	jmp	cpu_store
isv30:	
	call	queue
	jz	isv20
	mov	$3,%cl
	jmp	cpu_store
isv20:	mov	$2,%cl
	jmp     cpu_store

is80286:mov	$6,%cl
	jmp	cpu_store

// ZF clear if the EFLAGS bits in DX (high word) can be toggled
eflag_toggles:
	.byte	0x66; pushf             // pushfd
	.byte	0x66; pop %ax           // pop eax
	.byte	0x66; mov %ax,%bx       // mov ebx,eax
	.byte	0x66,0xc1,0xe2,0x10     // shl edx,16: mask to the high word
	.byte	0x66; xor %dx,%ax       // xor eax,edx
	.byte	0x66; push %ax
	.byte	0x66; popf
	.byte	0x66; pushf
	.byte	0x66; pop %ax
	.byte	0x66; xor %bx,%ax       // changed bits
	.byte	0x66; push %bx          // restore
	.byte	0x66; popf
	.byte	0x66; test %dx,%ax      // test eax,edx
	ret

cpu_store:
#if UNUSED
	push	%cx		// Store processor name
	mov	$INITSEG,%ax
	mov	%ax,%es
	mov	$0x30,%di
	mov	$16,%cx
	cld
con_cp1:
	lodsb
	stosb
	or	%al,%al
	loopnz	con_cp1
	mov	$0x50,%di
	lea	v_id,%si
	mov	$13,%cx
	rep
	movsb
	pop	%cx
#endif
	mov	$INITSEG,%ax	// Store processor type
	mov	%ax,%ds
	mov	%cl,0x20
	call	getfpu
	mov	%al,0x21
	cli			// FIXME still required even w/o sti's above
	ret

// (ALCI, F1) maths coprocessor, in AL: 0 none, 1 8087, 2 80287, 3 80387,
// 4 built into the CPU (486DX and later). Uses 0x22-0x23 of INITSEG.
getfpu:
	.byte	0xdb,0xe3        // fninit
	mov	$100,%ax        // the 8087 needs time after FNINIT
1:	dec	%ax
	jnz	1b
	movw	$0x5a5a,0x22
	.byte	0xdd,0x3e,0x22,0x00 // fnstsw 0x22
	cmpb	$0,0x22
	jne	nofpu
	.byte	0xd9,0x3e,0x22,0x00 // fnstcw 0x22
	mov	0x22,%ax
	and	$0x103f,%ax
	cmp	$0x3f,%ax
	jne	nofpu
	mov	$1,%al          // 8086 class: 8087
	cmpb	$6,0x20
	jb	fpu_done
	cmpb	$255,0x20
	je	fpu_done
	mov	$4,%al          // 486 and later: built in
	cmpb	$8,0x20
	jae	fpu_done
	.byte	0xd9,0xe8       // fld1: 286 or 386, 287 or 387 by infinities
	.byte	0xd9,0xee       // fldz
	.byte	0xde,0xf9       // fdivp st(1),st: 1/0 = +inf
	.byte	0xd9,0xc0       // fld st
	.byte	0xd9,0xe0       // fchs: -inf
	.byte	0xde,0xd9       // fcompp
	.byte	0xdd,0x3e,0x22,0x00 // fnstsw 0x22
	mov	0x22,%ax
	sahf
	mov	$2,%al          // equal: projective infinity, 287
	je	fpu_done
	mov	$3,%al
	jmp	fpu_done
nofpu:	xor	%al,%al
fpu_done:
	.byte	0xdb,0xe3        // fninit
	ret

/*
!
! Determine the length of the prefetch queue. 8088/188/v20 has
! a 4 bytes queue, 8086/186/v30 has 6 bytes.
!
! In ROM we can't change the code, we must copy to RAM
! Using Kernel dataseg
!
*/
queue:
#ifdef CONFIG_ROMCODE
	pushw	%ds
	movw	$CONFIG_ROM_KERNEL_DATA,%ax
	movw	%ax,%es
	movw	%cs,%ax
	movw	%ax,%ds
	movw	$queue_start,%si
	xorw	%di,%di
	movw	$0x20,%cx
	cli
	cld
	rep movsw
	//sti
	xorw	%ax,%ax
	popw	%ds
	pushw	%es
	pushw	%ax
	lret
#endif
queue_start:

	mov	%cs,%ax
	mov	%ax,%es
	xor	%dx,%dx
	std
	lea	q_end,%di
#ifdef CONFIG_ROMCODE
        sub $queue_start,%di   //;we have new offset
#endif	
	mov	$0xfb,%al
	mov	$0x03,%cx
	cli
	rep
	stosb
	cld
	nop
	nop
	nop
	inc	%dx
q_end:	nop
	//sti

#ifdef CONFIG_ROMCODE
        ljmp $CONFIG_ROM_SETUP_CODE,$queue_end
queue_end:
#endif

	or	%dx,%dx
	ret

#if UNUSED
//
// The processor name must not be longer than 15 characters!
//
p8088:	.ascii "Intel 8088\0"
p8086:	.ascii "Intel 8086\0"
pv20:	.ascii "NEC V20\0"
pv30:	.ascii "NEC V30\0"
p80188:	.ascii "Intel 80188\0"
p80186:	.ascii "Intel 80186\0"
p80286:	.ascii "Intel 80286\0"
p80386:	.ascii "Intel 80386+\0"
px86:   .ascii "Unknown x86\0"
//
// Here is the CPU id stored
//
v_id:	.byte 0,0,0,0
v_id2:	.byte 0,0,0,0
v_id3:	.byte 0,0,0,0
	.byte 0
#endif
