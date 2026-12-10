/* vhead.S: the head of VIDEO.BIN, at fixed offsets read by the runtime
   (translator/pc.asm, rt_test.asm), the loaders and the test benches.
   The runtime jumps (far) to offset 0 once per frame. */
	.code16
	.text
	.global	_start, vr_hold, vr_owed, vr_mode, vr_opts, vr_scr, vr_map, vr_ret
	.global	st_full, st_all, st_cells, st_cellsh, st_lines, st_linesh, vr_drawn, st_drawn
_start:	.byte	0xE9			/* 0: jmp near vr_frame */
	.word	vr_frame - 3
	.byte	0x90
vr_mode: .byte	4			/* 4: display mode 0-4 */
vr_opts: .byte	0			/* 5: bits 0-1: frames skipped between two drawn; bit 2: no limit of 4 sprites a line; bit 3: frame interrupt kept for the game's wait; bit 4: pictures at half rate while the frame interrupt is off (timer driver); bit 5: the engine picks the speaker's note (vr_tone) */
vr_scr:	.word	0x7E00			/* 6: runtime scratch address in DS */
vr_map:	.byte	0,0,1,1,2,2,3,1,3,3,3,3,1,2,3,3	/* 8: TMS colour -> mode colour */
vr_ret:	.word	0, 0			/* 18h: where to go back (rt_render_back) */
st_full: .word	0			/* 1Ch: whole redraws... */
st_all:	.word	0			/* 1Eh: ...of which: too many ranges logged */
st_cells: .word	0			/* 20h: cells drawn (wraps) */
st_cellsh: .word 0			/* 22h */
st_lines: .word	0			/* 24h: sprite lines drawn (wraps) */
st_linesh: .word 0			/* 26h */
vr_drawn: .byte	0			/* 28h: 1 when a frame was drawn (benches) */
vr_hold: .byte	0			/* 29h: set by the timer driver: no picture this frame, the game is behind */
st_drawn: .word	0			/* 2Ah: frames drawn (wraps) */
vr_owed: .byte	0			/* 2Ch: 1 when a frame was held back and none drawn since */
	.byte	0
vr_tone: .word	0			/* 2Eh: with option bit 5, the offset of a routine the timer driver far-calls every tick (DS the Z80 space; AX the PIT divisor, 0 silent; the rest kept) */
