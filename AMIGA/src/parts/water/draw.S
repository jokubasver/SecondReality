| RAYSCRL: the sword's reflections.
|
| void ray_draw(const struct run *r, u8 *screen)
|   r: runs of scroll buffer pixels: map, sword strip (0 or colour 16-31) at
|   the row's position now and when this map was last drawn, number of
|   pixels (0 ends the list).  The map has for each pixel its column, the
|   bytes that follow, and the screen pixels it shows at: (byte offset,
|   bit | background colour * 2 << 8).  Where a pixel's colour changed, its
|   screen pixels get the bits that differ flipped (colour = the sword's,
|   or the background's where it has gone).

PL = 8000

	.text
	.globl	ray_draw
ray_draw:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a6
	move.l	52(sp),a1
.Lrun:	movem.l	(a6)+,a0/a2-a3
	move.w	(a6)+,d7
	beq	.Lend
	subq.w	#1,d7
.Lpix:	move.w	(a0)+,d6		| column
	move.w	(a0)+,d3
	move.b	0(a2,d6.w),d0
	cmp.b	0(a3,d6.w),d0
	bne.s	.Lchg
	add.w	d3,a0
	dbra	d7,.Lpix
	bra.s	.Lrun
.Lchg:	lsr.w	#2,d3
	subq.w	#1,d3
	moveq	#0,d1
	move.b	0(a3,d6.w),d1		| old colour
	beq.s	.Lone
	tst.b	d0
	beq.s	1f
	| sword before and now: the same bits for all screen pixels
	eor.b	d0,d1
	add.w	d1,d1
	move.w	.Lat(pc,d1.w),d1
	jmp	.Lat(pc,d1.w)
	| sword and background: depends on the pixel
.Lone:	move.b	d0,d1
1:	add.w	d1,d1
.Lp:	move.w	(a0)+,d4
	lea	0(a1,d4.w),a5
	moveq	#0,d5
	move.b	(a0)+,d5
	move.b	(a0)+,d2
	eor.w	d1,d5
	move.w	.Lbt-32(pc,d5.w),d5
	jmp	.Lbt(pc,d5.w)
.Lbt:
	.irp	c,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.word	.Lb\c-.Lbt
	.endr
.Lat:	.word	0
	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
	.word	.La\c-.Lat
	.endr
.Lend:	movem.l	(sp)+,d2-d7/a2-a6
	rts
	.macro	FLIP c
	.irp	p,0,1,2,3,4
	.if	(\c>>\p)&1
	bchg	d2,\p*PL(a5)
	.endif
	.endr
	.endm
	.irp	c,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
.La\c:	move.w	(a0)+,d4
	lea	0(a1,d4.w),a5
	move.w	(a0)+,d2
	FLIP	\c
	dbra	d3,.La\c
	dbra	d7,.Lpix
	bra	.Lrun
	.endr
	.irp	c,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
.Lb\c:	FLIP	\c
	dbra	d3,.Lp
	dbra	d7,.Lpix
	bra	.Lrun
	.endr
