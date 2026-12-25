| MINVBALL: project and draw the balls and their shadows.
|
| void dots_draw(const s16 *dots, const s16 *end, int sin98, int cos98,
|                const s16 *dtab, const u32 *pat, u8 *const *row, u8 *buf)
|   dots: x, y, z, yadd per ball.  buf: interleaved planes, 42 bytes per
|   plane row, 210 per row; row: address of each row in it.
|   sin98, cos98: rotation * 9/8 (the aspect of the original's 320x200),
|   so the depth is scaled as well: d = bp * 9/8.
|   dtab: 4 words per d / 8: 2^22 / bp; dots_code[] entry of the depth
|   shade (dots_code[0] when the shadow is off the screen: no ball);
|   shadow row * 210 - 32768; 0.
|   pat: 16 longs each for the ball's narrow rows (.XX.), the wide row
|   (XXXX) and the shadow (XX.), by x & 15; pat points at the second
|   table.
| Planes 1-4 hold the colour code of the depth shade, plane 0 the ball
| centres and the shadows.

ROW = 210
PLN = 42

	.text
	.globl	dots_draw, dots_code
dots_draw:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a1
	move.l	52(sp),a0
	move.l	56(sp),d6
	move.l	60(sp),d7
	move.l	64(sp),a2
	move.l	68(sp),a4
	move.l	72(sp),a5
	move.l	76(sp),a6
	add.l	#32768,a6
.Lloop:
	movem.w	(a1)+,d0-d3		| x, y, z, (yadd)
	move.w	d2,d3
	muls	d7,d3			| z * cos
	move.w	d0,d4
	muls	d6,d4			| x * sin
	sub.l	d4,d3
	swap	d3
	add.w	#9000*9/8,d3		| d
	and.w	#0xfff8,d3
	muls	d7,d0			| x * cos
	muls	d6,d2			| z * sin
	add.l	d2,d0
	add.l	d0,d0
	swap	d0
	lea	0(a2,d3.w),a3
	move.w	(a3)+,d3		| 2^22 / bp
	muls	d3,d0
	add.l	d0,d0
	swap	d0
	add.w	#160,d0			| X
	cmp.w	#316,d0
	bhi	.Lnext
	move.w	(a3)+,d2		| routine of the shade
	move.w	d0,d4
	add.w	d4,d4
	add.w	d4,d4
	and.w	#60,d4			| pattern offset
	lsr.w	#3,d0
	and.w	#0xfffe,d0		| word offset
	| shadow
	move.w	(a3),a3
	add.l	a6,a3
	add.w	d0,a3
	muls	d3,d1			| y * 2^22 / bp
	move.l	64(a4,d4.w),d5
	or.l	d5,(a3)
	| ball
	swap	d1
	add.w	#100,d1
	cmp.w	#199,d1
	bhi	.Lnext
	add.w	d1,d1
	add.w	d1,d1
	move.l	0(a5,d1.w),a3
	add.w	d0,a3
	move.l	0(a4,d4.w),d3
	move.l	-64(a4,d4.w),d5
	jmp	.Lcode(pc,d2.w)

	| one routine per colour code: the three rows in its planes
.Lcode:
	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
.Lc\c:	or.l	d5,ROW(a3)
	.irp	p,1,2,3,4
	.if	(\c>>(\p-1))&1
	or.l	d5,PLN*\p(a3)
	or.l	d3,ROW+PLN*\p(a3)
	or.l	d5,2*ROW+PLN*\p(a3)
	.endif
	.endr
	cmp.l	a0,a1
	bne	.Lloop
	movem.l	(sp)+,d2-d7/a2-a6
	rts
	.endr

.Lnext:	cmp.l	a0,a1
	bne	.Lloop
	movem.l	(sp)+,d2-d7/a2-a6
	rts

	.balign	2
dots_code:
	.word	.Lnext-.Lcode
	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
	.word	.Lc\c-.Lcode
	.endr
	.balign	4

| void dots_phys(s16 *dots, int count, const u8 *spawn, int n, int gravity, int gravd)
|   gravity and floor bounces for n 70 Hz phases; a ball dropped in phase
|   spawn[b] (1..n) gets n + 1 - spawn[b] steps, the others n
	.globl	dots_phys
dots_phys:
	movem.l	d2-d7/a2-a4,-(sp)
	move.l	40(sp),a0		| dots
	move.l	44(sp),d7		| count
	move.l	48(sp),a1		| spawn
	move.l	52(sp),d6		| n
	move.l	56(sp),d4		| gravity
	move.l	60(sp),d5		| gravd
	subq.w	#1,d7
	bmi	9f
	move.w	#8105,a2
	move.w	d4,d0
	muls	d6,d0
	move.w	d0,a3			| yadd grows by g * n
	move.w	d6,d1
	addq.w	#1,d1
	muls	d1,d0
	asr.l	#1,d0
	move.w	d0,a4			| y by yadd * n + g * n * (n + 1) / 2
	| The path between bounces is convex: when the last step is above
	| the floor, all were, and the sums are exact.
1:	move.b	(a1)+,d3
	bne.s	2f
	cmp.w	#16,d6
	bhi.s	7f
	move.w	6(a0),d0
	move.w	d0,d1
	muls	d6,d1
	add.w	2(a0),d1
	add.w	a4,d1
	cmp.w	a2,d1
	bge.s	7f
	add.w	a3,d0
	move.w	d1,2(a0)
	move.w	d0,6(a0)
	addq.l	#8,a0
	dbf	d7,1b
	bra.s	9f

7:	moveq	#1,d3			| step by step
2:	and.w	#0xff,d3
	neg.w	d3
	add.w	d6,d3			| n + 1 - spawn steps, less one for dbf
	bmi.s	5f
	move.w	2(a0),d1		| y
	move.w	6(a0),d0		| yadd
3:	add.w	d4,d0
	add.w	d0,d1
	cmp.w	a2,d1
	bge.s	6f
4:	dbf	d3,3b
	move.w	d1,2(a0)
	move.w	d0,6(a0)
5:	addq.l	#8,a0
	dbf	d7,1b
9:	movem.l	(sp)+,d2-d7/a2-a4
	rts
6:	neg.w	d0			| bounce: yadd = (s16)(-yadd * gravd) >> 4
	muls	d5,d0
	asr.w	#4,d0
	add.w	d0,d1
	bra.s	4b
