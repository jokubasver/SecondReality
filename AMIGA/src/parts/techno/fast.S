| TECHNO: the per line loops

	.text

| void bars_dda(u16 *dst, int n, u32 o, s32 d, const u16 *lut, int base)
|   dst[i] = base + lut[o >> 16], o += d for n > 0 rows
	.globl	bars_dda
bars_dda:
	movem.l	d2-d4,-(sp)
	move.l	16(sp),a0
	movem.l	20(sp),d0-d2		| n, o, d
	move.l	32(sp),a1
	move.l	36(sp),d3
	subq.w	#1,d0
1:	move.l	d1,d4
	swap	d4
	add.w	d4,d4
	move.w	0(a1,d4.w),d4
	add.w	d3,d4
	move.w	d4,(a0)+
	add.l	d2,d1
	dbra	d0,1b
	movem.l	(sp)+,d2-d4
	rts

| void bars_list(u16 *dst, u16 *const *rows, int n)
|   the four layers' pointers for n (a multiple of 4) lines into the copper
|   list; dst: the first line's first data word, 20 bytes per line
	.globl	bars_list
bars_list:
	movem.l	a2-a4,-(sp)
	move.l	16(sp),a0
	move.l	20(sp),a1
	move.l	24(sp),d0
	movem.l	(a1),a1-a4
	lsr.w	#2,d0
	subq.w	#1,d0
1:
	.irp	i,0,1,2,3
	move.w	(a1)+,20*\i(a0)
	move.w	(a2)+,20*\i+4(a0)
	move.w	(a3)+,20*\i+8(a0)
	move.w	(a4)+,20*\i+12(a0)
	.endr
	lea	80(a0),a0
	dbra	d0,1b
	movem.l	(sp)+,a2-a4
	rts

| void bars_shift(const u16 *line, u16 *dst, int size, int stride, int step)
|   copies of a line of dots, shifted left by step, 2 * step .. 15 (step 1
|   or 2), to dst + stride, dst + 2 * stride ..; the line starts with a black
|   word.  size: BLTSIZE (as rows without a gap, dots shift through them)
	.globl	bars_shift
bars_shift:
	movem.l	d2-d5,-(sp)
	move.l	20(sp),a0
	movem.l	24(sp),d0-d3		| dst, size, stride, step
	addq.l	#2,a0
	ror.w	#4,d3			| shift per copy
	move.w	#0x09f0,d4
	lea	0xdff000,a1
	btst	#6,2(a1)
1:	btst	#6,2(a1)
	bne.s	1b
	moveq	#-1,d5
	move.l	d5,0x44(a1)		| BLTAFWM, BLTALWM
	clr.w	0x42(a1)		| BLTCON1
	clr.l	0x64(a1)		| BLTAMOD, BLTDMOD
	sub.w	d3,d4			| shift right by 16 - step from the next word
2:	add.l	d2,d0
	btst	#6,2(a1)
3:	btst	#6,2(a1)
	bne.s	3b
	move.w	d4,0x40(a1)
	move.l	a0,0x50(a1)		| A
	move.l	d0,0x54(a1)		| D
	move.w	d1,0x58(a1)
	sub.w	d3,d4
	cmp.w	#0x1000,d4
	bhs.s	2b
	movem.l	(sp)+,d2-d5
	rts

| void circ_lines(u16 *dst, const u8 *wave, int phase, const u16 *tab, int n)
|   the second circle field's shift for n lines: dst = the first line's
|   BPLCON1 data word, then BPL2MOD 4 bytes on; 12 bytes per line.
|   wave[1024]: 4 * step of the wobble, 9 steps further each line;
|   tab: per step BPLCON1, first word (in bytes)
	.globl	circ_lines
circ_lines:
	movem.l	d2-d6/a2,-(sp)
	movem.l	28(sp),a0-a1
	move.l	36(sp),d0
	move.l	40(sp),a2
	move.l	44(sp),d6
	move.w	#1023,d3
	and.w	d3,d0
	moveq	#0,d1
	move.b	0(a1,d0.w),d1
	move.w	2(a2,d1.w),d4		| first word of this line
	subq.w	#1,d6
1:	move.w	0(a2,d1.w),(a0)
	add.w	#9,d0
	and.w	d3,d0
	move.b	0(a1,d0.w),d1
	move.w	2(a2,d1.w),d2		| and of the next one
	move.w	d2,d5
	sub.w	d4,d5
	add.w	#68-42,d5		| (BB, techno.c)
	move.w	d5,4(a0)
	move.w	d2,d4
	lea	12(a0),a0
	dbra	d6,1b
	movem.l	(sp)+,d2-d6/a2
	rts

| void circ_rows(const u8 *src, u8 *dst, int half, int n, const u8 *mirrored)
|   n > 0 rows of half (even) bytes, each followed by its mirror image
	.globl	circ_rows
circ_rows:
	movem.l	d2-d3/a2-a4,-(sp)
	move.l	24(sp),a0
	move.l	28(sp),a1
	move.l	32(sp),d2
	move.l	36(sp),d3
	move.l	40(sp),a2
	lsr.w	#1,d2
	subq.w	#1,d2
	subq.w	#1,d3
	moveq	#0,d0
1:	move.w	d2,d1
	lea	4(a1),a3
	add.w	d2,a3
	add.w	d2,a3
	add.w	d2,a3
	add.w	d2,a3			| the end of the row
	move.l	a3,a4
2:	move.b	(a0)+,d0
	move.b	d0,(a1)+
	move.b	0(a2,d0.w),-(a3)
	move.b	(a0)+,d0
	move.b	d0,(a1)+
	move.b	0(a2,d0.w),-(a3)
	dbra	d1,2b
	move.l	a4,a1
	dbra	d3,1b
	movem.l	(sp)+,d2-d3/a2-a4
	rts
