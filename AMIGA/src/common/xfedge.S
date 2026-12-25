| Edge pixels for XOR filled shapes, in up to three bitplanes at once.
|
| void xf_rows(u8 *p0, u8 *p1, u8 *p2, u32 x, u32 step, int off, int n, int mode)
|   toggles one pixel in each of n > 0 rows of 40 bytes, starting at byte
|   offset off; x and step: fraction in the high word, integer in the low.
|   mode: number of planes - 1, + 3 to clamp x to 0..319.

	.text
	.macro	ROWS np, clamp
9:	move.w	d0,d1
	.if	\clamp
	cmp.w	#319,d1
	bls.s	8f
	add.w	d1,d1			| below 0: 0, above: 319
	subx.w	d1,d1
	not.w	d1
	and.w	#319,d1
8:
	.endif
	move.w	d1,d2
	not.w	d2
	lsr.w	#3,d1
	add.w	d3,d1
	bchg	d2,0(a0,d1.w)
	.if	\np > 1
	bchg	d2,0(a1,d1.w)
	.endif
	.if	\np > 2
	bchg	d2,0(a2,d1.w)
	.endif
	add.w	d5,d3
	add.l	d4,d0
	addx.w	d7,d0
	dbra	d6,9b
	movem.l	(sp)+,d2-d7/a2
	rts
	.endm

	.globl	xf_rows
xf_rows:
	movem.l	d2-d7/a2,-(sp)
	movem.l	32(sp),a0-a2
	move.l	44(sp),d0
	move.l	48(sp),d4
	move.l	52(sp),d3
	move.l	56(sp),d6
	subq.w	#1,d6
	moveq	#40,d5
	moveq	#0,d7
	move.l	60(sp),d1
	add.w	d1,d1
	move.w	.Ltab(pc,d1.w),d1
	jmp	.Ltab(pc,d1.w)
.Ltab:	.word	.L1-.Ltab,.L2-.Ltab,.L3-.Ltab,.L4-.Ltab,.L5-.Ltab,.L6-.Ltab
.L1:	ROWS	1,0
.L2:	ROWS	2,0
.L3:	ROWS	3,0
.L4:	ROWS	1,1
.L5:	ROWS	2,1
.L6:	ROWS	3,1
