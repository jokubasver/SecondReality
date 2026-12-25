| Dot rings for TUNNELI.
|
| void tun_draw(const s16 *ring, const struct slot *s, int n, const s16 *mid,
|               u8 *buf, const s16 *mul40)
|   n rings from far to near, one per slot; ring: x, y, group (0 = none, 2 or
|   4) of the first one, the others are before it; mid: x, y in the middle of
|   the screen; buf: the picture's middle row at column 0; mul40[y] = 40 * y
|
| struct slot { u8 *code; s16 left, right; const s16 *xs; u16 mask[2]; }
|   code: 8 times (for x & 7) CODE bytes: the left half's dots from the edge
|   to the middle and jmp (a3), CODEL bytes, then the right half's and rts,
|   as bset dN,offset(a1) twice per pair of dots above each other
|   left, right: the ring is all on the screen for left <= x <= right
|   xs: the 33 pairs' columns, from the left
|   mask: 2 * planes (1..7) for either group

PLANE = 316 * 40			| (tunneli.c)
CODEL = 17 * 8 + 2
CODE = CODEL + 16 * 8 + 2

	.text
	.globl	tun_draw
tun_draw:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a5
	move.l	52(sp),a4
	move.l	60(sp),a0
	move.l	(a0),d6			| x, y
	move.l	64(sp),a0
	move.l	68(sp),a6
	move.l	d6,-(sp)
	move.w	60+2(sp),-(sp)		| n
	moveq	#3,d4			| dN = 7 - N for column N of a byte
	moveq	#2,d5
	moveq	#1,d6
	moveq	#0,d7
	bra	.Lnext

.Lloop:	movem.w	(a5),d0-d2
	subq.l	#6,a5
	tst.w	d2
	beq	.Lskip
	sub.w	2(sp),d0
	sub.w	4(sp),d1
	move.l	(a4)+,a2
	moveq	#7,d3
	and.w	d0,d3
	add.w	d3,d3
	add.w	.Lshift(pc,d3.w),a2	| the left half
	lea	CODEL(a2),a3		| the right half
	cmp.w	(a4)+,d0
	blt.s	.Lleft
.Ll:	cmp.w	(a4)+,d0
	bgt.s	.Lright
.Lr:	addq.l	#4,a4
	add.w	d1,d1
	move.w	0(a6,d1.w),d1
	asr.w	#3,d0
	add.w	d0,d1
	lea	0(a0,d1.w),a1
	move.w	-2(a4,d2.w),d2
	addq.l	#4,a4
	move.w	.Ljump(pc,d2.w),d2
	jmp	.Ljump(pc,d2.w)

.Lskip:	lea	16(a4),a4
.Lnext:	subq.w	#1,(sp)
	bpl	.Lloop
.Lend:	addq.l	#6,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts

.Lshift:
	.word	0,CODE,2*CODE,3*CODE,4*CODE,5*CODE,6*CODE,7*CODE
.Ljump:	.word	.Lnext-.Ljump
	.irp	m,1,2,3,4,5,6,7
	.word	.Lm\m-.Ljump
	.endr

	| leave out the pairs beside the screen
.Lleft:	move.l	2(a4),a1
	move.w	d0,d3
	neg.w	d3
	cmp.w	(a1)+,d3		| column + x < 0
	ble	.Ll
1:	addq.l	#8,a2
	cmp.w	(a1)+,d3
	bgt.s	1b
	bra	.Ll
.Lright:
	move.l	(a4),a1
	lea	66(a1),a1
	move.w	#319,d3
	sub.w	d0,d3
	cmp.w	-(a1),d3		| column + x > 319
	bge	.Lr
1:	addq.l	#8,a3
	cmp.w	-(a1),d3
	blt.s	1b
	bra	.Lr

	.irp	m,1,2,3,4,5,6,7
.Lm\m:	moveq	#7,d0
	moveq	#6,d1
	moveq	#5,d2
	moveq	#4,d3
	.if	\m&1
	jsr	(a2)
	.endif
	.if	\m&6
	lea	PLANE(a1),a1
	.if	\m&2
	jsr	(a2)
	.endif
	.if	\m&4
	lea	PLANE(a1),a1
	jsr	(a2)
	.endif
	.endif
	subq.w	#1,(sp)
	bpl	.Lloop
	bra	.Lend
	.endr

| void tun_code(u8 *code, const s16 *xs, const u8 *v)
|   makes the code of a ring: 33 pairs of dots at column xs, v rows above and
|   below the middle
	.globl	tun_code
tun_code:
	movem.l	d2-d7/a2-a4,-(sp)
	move.l	40(sp),a0
	moveq	#0,d7			| x & 7
1:	move.l	44(sp),a1
	move.l	48(sp),a2
	moveq	#16,d6
2:	move.w	(a1)+,d0
	moveq	#0,d1
	move.b	(a2)+,d1
	bsr.s	.Lpair
	dbra	d6,2b
	move.w	#0x4ed3,(a0)+		| jmp (a3)
	lea	32(a1),a3
	lea	16(a2),a4
	moveq	#15,d6
3:	move.w	-(a3),d0
	moveq	#0,d1
	move.b	-(a4),d1
	bsr.s	.Lpair
	dbra	d6,3b
	move.w	#0x4e75,(a0)+		| rts
	addq.w	#1,d7
	cmp.w	#8,d7
	bne.s	1b
	movem.l	(sp)+,d2-d7/a2-a4
	rts
.Lpair:	add.w	d7,d0
	moveq	#7,d2
	and.w	d0,d2
	asr.w	#3,d0
	ror.w	#7,d2			| << 9
	or.w	#0x01e9,d2		| bset dN,d16(a1)
	mulu	#40,d1
	move.w	d2,(a0)+
	move.w	d0,d3
	add.w	d1,d3
	move.w	d3,(a0)+
	tst.w	d1
	beq.s	4f
	move.w	d2,(a0)+
	sub.w	d1,d0
	move.w	d0,(a0)+
	rts
4:	move.l	#0x4e714e71,(a0)+	| at the side: just one dot
	rts
