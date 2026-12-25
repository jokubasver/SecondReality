| Dot ring plotter for TUNNELI.
| void tun_ring(const u16 *p, int n, u8 *plane, int off, int mask)
|   p   : n pairs of dots: bit number, offsets of the two dots
|   plane: first of 4 planes, 8000 bytes apart; off: added to the offsets
|   mask: which planes get the dots (bits 0..3); + 16: all are on the
|   screen, no clipping at the top and bottom

	.text
	.globl	tun_ring
tun_ring:
	movem.l	d2-d5/a2-a4,-(sp)
	movem.l	32(sp),a0
	move.l	36(sp),d3
	move.l	40(sp),a1
	move.l	44(sp),d5
	move.l	48(sp),d0
	subq.w	#1,d3
	move.w	#8000,d4
	btst	#4,d0
	beq.s	1f
	add.w	d5,a1			| (clipped: added to the offsets)
1:	lea	8000(a1),a2
	lea	16000(a1),a3
	lea	24000(a1),a4
	add.w	d0,d0
	move.w	.Ljt(pc,d0.w),d0
	jmp	.Ljt(pc,d0.w)
.Ljt:
	.irp	c,0,1
	.word	.Ldone-.Ljt
	.irp	m,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
	.word	.Lm\c\()_\m-.Ljt
	.endr
	.endr
.Ldone:	movem.l	(sp)+,d2-d5/a2-a4
	rts

	.macro	DOT m, o
	.if	(\m)&1
	bset	d0,0(a1,\o\().w)
	.endif
	.if	(\m)&2
	bset	d0,0(a2,\o\().w)
	.endif
	.if	(\m)&4
	bset	d0,0(a3,\o\().w)
	.endif
	.if	(\m)&8
	bset	d0,0(a4,\o\().w)
	.endif
	.endm

	.irp	m,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
.Lm0_\m:
1:	move.w	(a0)+,d0
	move.w	(a0)+,d1
	move.w	(a0)+,d2
	add.w	d5,d1
	cmp.w	d4,d1
	bhs.s	2f
	DOT	\m, d1
2:	add.w	d5,d2
	cmp.w	d4,d2
	bhs.s	3f
	DOT	\m, d2
3:	dbra	d3,1b
	bra	.Ldone
.Lm1_\m:
1:	move.w	(a0)+,d0
	move.w	(a0)+,d1
	move.w	(a0)+,d2
	DOT	\m, d1
	DOT	\m, d2
	dbra	d3,1b
	bra	.Ldone
	.endr
