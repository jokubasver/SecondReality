| MINVBALL: move the balls, project and draw them and their shadows.
|
| void dots_run(struct ball *b, const struct dots *t, u8 *buf, int rot, int n,
|               int gravity, int gravd)
|   struct ball { const u32 *turn; u16 angle; s16 yadd, y; }
|     turn: this distance from the middle in the table of dots_turn();
|     angle: 4 * (0..511)
|     y, yadd: height and speed, or a pointer s16 *path
|   n: 70 Hz phases to move on, or 0: the height is path[gravity] (time)
|   buf: ROWS rows of four interleaved planes, 42 bytes each: plane 0 has the
|   ball centres and the shadows, planes 1-3 the code of the depth's shade
|
| struct dots (all offsets are for buf + 32768):
|   s16 row[768]        offset of row -512..255 (100 = the middle); those off
|                       the screen: an extra row nobody sees
|   x[322], 16 bytes    2 * word; 0: the ball's 4 dots are in one word:
|                       shadow, rows 1 and 3 (.XX.), row 2 (XXXX) as words;
|                       or 1024: the same as longs.  x[320] = no ball: 0s;
|                       x[321]: 2048, for the ball after the last one, which
|                       ends the loop
|   depth[601], 8 bytes 2^22 / depth, offset of the shadow's row, 128 * code;
|                       the last one: 0s

ROW = 168
PLN = 42
FLOOR = 8105
ROW0 = 512 * 2				| in struct dots
X = 768 * 2
DEPTH = X + 322 * 16

	.text
	.globl	dots_run
dots_run:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a1
	move.l	52(sp),a0
	move.l	56(sp),a6
	move.l	60(sp),d7
	move.l	64(sp),d0		| n
	move.l	68(sp),d6
	lea	X(a0),a4
	lea	DEPTH(a0),a5
	lea	ROW0(a0),a0
	add.l	#32768,a6
	add.w	d6,d6
	move.w	#0x7fc,d2
	subq.w	#1,d0
	move.w	d0,-(sp)		| 0(sp): n - 1, 76(sp): gravd (word)
	bmi	.Lloopt
	asr.w	#1,d6
	subq.w	#1,d0
	beq	.Lloop2
	subq.w	#1,d0
	beq	.Lloop3
	subq.w	#1,d0
	beq	.Lloop4
	bra	.Lloop0
GRAVD = 76

	.macro	OR s, code
	.if	\code
	| the first plane it has is at (a2)
	.if	\code&1
	.set	at,PLN
	.elseif	\code&2
	.set	at,PLN*2
	.else
	.set	at,PLN*3
	.endif
	lea	at(a6,d3.w),a2
	or.\s	d4,(a2)
	or.\s	d5,ROW(a2)
	or.\s	d4,2*ROW(a2)
	or.\s	d4,ROW-at(a2)
	.irp	p,2,3
	.if	((\code>>(\p-1))&1)&&(at-PLN*\p)
	or.\s	d4,PLN*\p-at(a2)
	or.\s	d5,ROW+PLN*\p-at(a2)
	or.\s	d4,2*ROW+PLN*\p-at(a2)
	.endif
	.endr
	.endif
	.endm

	.macro	BALLS n
.Lloop\n:
	move.l	(a1)+,a3
	move.w	(a1)+,d0
	add.w	d7,d0
	.ifc	\n,t
	and.w	d2,d0
	move.l	0(a3,d0.w),d1		| depth record, column record
	move.l	(a1)+,a2
	move.w	0(a2,d6.w),d3
	.else
	and.w	#0x7fc,d0
	move.l	0(a3,d0.w),d1
	move.w	(a1)+,d2
	move.w	(a1)+,d3
	.if	\n
	.rept	\n
	add.w	d6,d2
	add.w	d2,d3
	.endr
	| (the path between bounces is convex: when the last step is above the
	| floor, all were)
	cmp.w	#FLOOR,d3
	bge	.Lbounce\n
	.else
	bra	.Lbounce\n
	.endif
.Lback\n:
	movem.w	d2-d3,-4(a1)
	.endif
	lea	0(a4,d1.w),a2
	swap	d1
	lea	0(a5,d1.w),a3
	muls	(a3)+,d3
	swap	d3
	add.w	d3,d3
	move.w	0(a0,d3.w),d3
	move.w	(a2)+,d0
	add.w	d0,d3			| the ball
	add.w	(a3)+,d0		| its shadow
	move.w	(a2)+,d1
	add.w	(a3),d1
	jmp	.Lcode\n(pc,d1.w)
	.balign	2
.Lcode\n:
	.irp	c,0,1,2,3,4,5,6,7
	.org	.Lcode\n+128*\c
	move.w	(a2)+,d4
	or.w	d4,0(a6,d0.w)
	move.w	(a2)+,d4
	move.w	(a2),d5
	OR	w,\c
	bra	.Lloop\n
	.endr
	.irp	c,0,1,2,3,4,5,6,7
	.org	.Lcode\n+1024+128*\c
	move.l	(a2)+,d4
	or.l	d4,0(a6,d0.w)
	move.l	(a2)+,d4
	move.l	(a2),d5
	OR	l,\c
	bra	.Lloop\n
	.endr
	.org	.Lcode\n+2048		| the ball after the last one
	bra	.Lend

	.ifnc	\n,t
.Lbounce\n:
	move.w	-4(a1),d2
	move.w	-2(a1),d3
	move.w	(sp),d4
1:	add.w	d6,d2
	add.w	d2,d3
	cmp.w	#FLOOR,d3
	blt.s	2f
	neg.w	d2			| yadd = (s16)(-yadd * gravd) >> 4
	muls	GRAVD(sp),d2
	asr.w	#4,d2
	add.w	d2,d3
2:	dbra	d4,1b
	bra	.Lback\n
	.endif
	.endm

	BALLS	t
	BALLS	2
	BALLS	3
	BALLS	4
	BALLS	0

.Lend:	addq.l	#2,sp
	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void dots_path(s16 *path, int n, int y, int yadd, int gravity, int gravd)
|   the heights of a ball for n phases
	.globl	dots_path
dots_path:
	movem.l	d2-d5,-(sp)
	move.l	20(sp),a0
	movem.l	24(sp),d0-d4
	subq.w	#1,d0
1:	add.w	d3,d2
	add.w	d2,d1
	cmp.w	#FLOOR,d1
	blt.s	2f
	neg.w	d2
	muls	d4,d2
	asr.w	#4,d2
	add.w	d2,d1
2:	move.w	d1,(a0)+
	dbra	d0,1b
	movem.l	(sp)+,d2-d5
	rts

| void dots_turn(u32 *to, int down, int s, int c, int first, int n, int step,
|                const s16 *inv)
|   n distances first, first + step .. at one angle (s, c: sine and cosine
|   * 16384), and the same mirrored:
|   to[0], to[512] ..: depth / 32 * 8 << 16 | column * 16; to[down] ..: the
|   mirrored one.  inv[depth / 32]: 81 * 65536 / depth
	.globl	dots_turn
dots_turn:
	movem.l	d2-d7/a2-a4,-(sp)
	move.l	40(sp),a0
	move.l	44(sp),d0
	add.l	d0,d0
	add.l	d0,d0
	lea	0(a0,d0.l),a1
	move.l	68(sp),a2
	move.w	66(sp),d0
	bsr.s	.Lscale
	move.l	d5,a3			| per step
	move.l	d6,a4
	move.w	58(sp),d0
	bsr.s	.Lscale
	add.l	#10125<<16,d6
	move.l	60(sp),d7
	subq.w	#1,d7
1:	move.l	d6,d0
	swap	d0			| depth
	lsr.w	#5,d0
	add.w	d0,d0
	move.w	0(a2,d0.w),d1
	add.w	d0,d0
	add.w	d0,d0			| its record
	move.l	d5,d2
	swap	d2
	muls	d1,d2
	add.l	#0x8000,d2
	swap	d2			| column from the middle
	asl.w	#4,d2
	move.w	#160*16,d3
	move.w	d3,d4
	add.w	d2,d3
	sub.w	d2,d4
	cmp.w	#316*16,d3
	bls.s	2f
	move.w	#320*16,d3
2:	cmp.w	#316*16,d4
	bls.s	3f
	move.w	#320*16,d4
3:	move.w	d0,(a0)+
	move.w	d3,(a0)
	move.w	d0,(a1)+
	move.w	d4,(a1)
	lea	2046(a0),a0
	lea	2046(a1),a1
	add.l	a3,d5
	add.l	a4,d6
	dbra	d7,1b
	movem.l	(sp)+,d2-d7/a2-a4
	rts

	| d5, d6 = across and away * 65536 at distance d0 (* 9 / 32 for the
	| depth)
.Lscale:
	move.w	50+4(sp),d5
	move.w	54+4(sp),d6
	muls	d0,d5
	muls	d0,d6
	add.l	d5,d5
	add.l	d5,d5
	move.l	d6,d1
	asr.l	#3,d1
	add.l	d1,d6
	rts
