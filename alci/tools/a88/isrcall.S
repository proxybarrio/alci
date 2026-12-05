/* isrcall.S: for fuzz.py's interrupt mode (FZISR=1). Test code only.

   void isr_call(unsigned short *in, unsigned short *out)

   in and out: ax bx cx dx si di bp es ds flags sp (11 words); in's sp is
   written here, as sp must be after the interrupt. Loads every register (ds, bp and the flags too) from in,
   raises int VEC (0xf0 unless -DVEC=...) and stores what came back in out. An interrupt proc
   must give all of them back as they were; sp shows a push or pop that
   did not balance. ss is the data segment (ELKS: ss = ds), so out is
   reached through ss whatever ds came back as.

   The far variant (medium model) only differs in the return and in
   where the arguments are. */

#ifndef VEC
#define VEC 0xf0
#endif
	.code16
	.arch	i8086,nojumps
#ifdef FAR
	.section	.fartext.isrcall$,"ax",@progbits
	.set	ARGS, 6
#else
	.text
	.set	ARGS, 4
#endif
	.global	isr_call
isr_call:
	pushw	%bp
	movw	%sp,	%bp
	pushw	%si
	pushw	%di
	pushw	%es
	pushw	%ds
	movw	ARGS(%bp),	%bx
	movw	%sp,	20(%bx)		/* sp as it must be after the interrupt */
	pushw	18(%bx)			/* flags */
	pushw	12(%bx)			/* bp */
	pushw	2(%bx)			/* bx */
	pushw	16(%bx)			/* ds */
	movw	(%bx),	%ax
	movw	4(%bx),	%cx
	movw	6(%bx),	%dx
	movw	8(%bx),	%si
	movw	10(%bx),	%di
	movw	14(%bx),	%es
	popw	%ds
	popw	%bx
	popw	%bp
	popfw
	int	$VEC
	pushfw
	pushw	%bp
	pushw	%bx
	movw	%sp,	%bx
	movw	%ss:ARGS+2+6+8(%bx),	%bx	/* out: past bx bp flags, ds es di si, old bp, return */
	movw	%ax,	%ss:(%bx)
	movw	%cx,	%ss:4(%bx)
	movw	%dx,	%ss:6(%bx)
	movw	%si,	%ss:8(%bx)
	movw	%di,	%ss:10(%bx)
	movw	%es,	%ss:14(%bx)
	movw	%ds,	%ss:16(%bx)
	popw	%ss:2(%bx)
	popw	%ss:12(%bx)
	popw	%ss:18(%bx)
	movw	%sp,	%ss:20(%bx)
	popw	%ds
	popw	%es
	popw	%di
	popw	%si
	popw	%bp
#ifdef FAR
	lret
#else
	ret
#endif
