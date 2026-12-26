| Inner loops of the vector animation player (vecplay.c).

BLTCON0	=	0x040
BLTAFWM	=	0x044
BLTCPT	=	0x048
BLTAPTL	=	0x052
BLTDPT	=	0x054
BLTSIZE	=	0x058
BLTBMOD	=	0x062
DMACONR	=	0x002

	.text

| Points: struct va_pt { s16 x, y; long way; } (way: x << 16 + y).

	.macro	REFILL t		| left (d6) is below 0: 16 bits more
	neg.w	d6
	moveq	#0,\t
	move.w	(a0)+,\t
	lsl.l	d6,\t
	or.l	\t,d7
	neg.w	d6
	add.w	#16,d6
	.endm
	.macro	DROP t			| d1 bits are done with
	lsl.l	d1,d7
	sub.w	d1,d6
	bpl.s	99f
	REFILL	\t
99:
	.endm
	.macro	PEEK			| d0 = the next 8 bits * 2
	move.l	d7,d0
	rol.l	#8,d0
	and.w	d4,d0
	add.w	d0,d0
	.endm
	.macro	RAW9 t			| d0.w = 9 bits as they are
	moveq	#9,d1
	move.l	d7,d0
	swap	d0
	lsr.w	#7,d0
	DROP	\t
	.endm

| void va_decode(struct va_dec *d)
|   The next picture: points move on, edges end, new points, new edges.  The
|   bit stream is described in vecplay.c.
|   d7 = the next bits (d6 + 16 of them), a0 = where they come from
TGAP	=	1280			| offsets in the tables
TSLOT	=	TGAP+512
TDX	=	TSLOT+512
TDY	=	TDX+512
TMASK	=	TDY+512
TPOINT	=	TMASK+512
TESC	=	TPOINT+512
	.globl	va_decode
va_decode:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a6
	move.l	(a6),a0
	move.l	4(a6),d7
	move.w	8(a6),d6
	move.w	#255,d4
	moveq	#0,d1
	| points in use
	RAW9	d5
	move.w	10(a6),d5
	move.w	d0,10(a6)
	move.l	16(a6),a2
	tst.w	d5
	beq	.Lmoved
	| every point goes on as before, plus a common change, plus its own
	lea	256(a2),a3
	move.l	20(a6),a1
	sub.l	a4,a4
	sub.l	a5,a5
	move.l	#0x80000000,a6		| (a new point: goes the way of the last)
	PEEK				| the common change
	lsr.w	#1,d0
	move.b	0(a2,d0.w),d1
	beq.s	1f
	add.w	d0,d0
	add.w	d0,d0
	move.l	0(a3,d0.w),d2
	DROP	d0
	bra.s	2f
1:	move.b	TESC+1(a2),d1
	DROP	d0
	bsr	.Lfar
2:	move.l	d2,a4
	subq.w	#1,d5
.Lmove:	move.l	d7,d0
	rol.l	#8,d0
	and.w	d4,d0
	move.b	0(a2,d0.w),d1
	beq.s	.Lmesc
	add.w	d0,d0
	add.w	d0,d0
	move.l	0(a3,d0.w),d2
	lsl.l	d1,d7
	sub.w	d1,d6
	bmi.s	.Lmbits
1:	move.l	4(a1),d3
	cmp.l	a6,d3
	beq.s	.Lmnew
	add.l	a4,d3
	add.l	d2,d3
2:	move.l	d3,a5
	add.l	d3,(a1)+
	move.l	d3,(a1)+
	dbra	d5,.Lmove
	bra.s	.Lmoved
.Lmnew:	move.l	a5,d3
	add.l	d2,d3
	bra.s	2b
.Lmbits:
	REFILL	d0
	bra.s	1b
.Lmesc:	move.b	TESC+1(a2),d1
	DROP	d0
	pea	1b(pc)
| d2 = 8 bits for x, 8 for y
.Lfar:	move.l	d7,d0
	swap	d0
	move.w	d0,d2
	ext.w	d2
	ext.l	d2
	asr.w	#8,d0
	swap	d0
	clr.w	d0
	add.l	d0,d2
	swap	d7
	clr.w	d7
	sub.w	#16,d6
	REFILL	d0
	rts

	| edges that end: the way back from the last one, the end of the list
	| takes the place
.Lmoved:
	move.l	48(sp),a6
	move.l	16(a6),a2
	lea	TGAP(a2),a2
	move.l	12(a6),a4
	move.l	a4,a3
	move.l	24(a6),a5
1:	PEEK
	move.b	0(a2,d0.w),d1
	beq.s	3f
	move.b	1(a2,d0.w),d0
	and.w	d4,d0
	DROP	d5
	tst.w	d0
	beq.s	4f
2:	add.w	d0,d0
	move.w	d0,d2
	add.w	d0,d0
	add.w	d2,d0
	sub.w	d0,a3
	movem.w	(a3),d0/d2/d3
	eor.w	d3,0(a5,d0.w)
	eor.w	d3,0(a5,d2.w)
	subq.l	#6,a4
	move.l	(a4),(a3)
	move.w	4(a4),4(a3)
	bra.s	1b
3:	move.b	TESC-TGAP+3(a2),d1
	DROP	d5
	RAW9	d5
	bra.s	2b

	| new points: way to the next number, x and y against the last one
4:	lea	TSLOT-TGAP(a2),a2
	lea	TDX-TSLOT(a2),a3
	move.l	20(a6),a1
	subq.l	#8,a1
	lea	TDY-TDX(a3),a6
	moveq	#0,d2
	moveq	#0,d3
1:	PEEK
	move.b	0(a2,d0.w),d1
	beq	6f
	move.b	1(a2,d0.w),d0
	and.w	d4,d0
	DROP	d5
	tst.w	d0
	beq	9f
2:	lsl.w	#3,d0
	add.w	d0,a1
	PEEK
	move.b	0(a3,d0.w),d1
	beq	7f
	move.b	1(a3,d0.w),d0
	ext.w	d0
	add.w	d0,d2
	DROP	d5
3:	PEEK
	move.b	0(a6,d0.w),d1
	beq	8f
	move.b	1(a6,d0.w),d0
	ext.w	d0
	add.w	d0,d3
	DROP	d5
4:	move.w	d2,(a1)
	move.w	d3,2(a1)
	move.l	#0x80000000,4(a1)
	bra	1b
6:	move.b	TESC-TSLOT+5(a2),d1
	DROP	d5
	RAW9	d5
	bra	2b
7:	move.b	TESC-TDX+7(a3),d1
	DROP	d5
	RAW9	d5
	move.w	d0,d2
	bra	3b
8:	move.b	TESC-TDY+9(a6),d1
	DROP	d5
	RAW9	d5
	move.w	d0,d3
	bra	4b

	| new edges, as chains: a point, { planes, the next point }, 0
9:	lea	TMASK-TSLOT(a2),a2
	lea	TPOINT-TMASK(a2),a3
.Lchain:
	bsr.s	.Lpoint
	bmi.s	9f
1:	PEEK
	move.b	0(a2,d0.w),d1
	move.b	1(a2,d0.w),d0
	and.w	d4,d0
	DROP	d5
	move.w	d0,d3
	beq.s	.Lchain
	cmp.w	#32,d3
	bne.s	2f
	move.w	0(a5,d2.w),d3		| what is missing here
2:	eor.w	d3,0(a5,d2.w)
	move.w	d2,(a4)+
	bsr.s	.Lpoint
	move.w	d2,(a4)+
	move.w	d3,(a4)+
	eor.w	d3,0(a5,d2.w)
	bra.s	1b
9:	move.l	48(sp),a6
	move.l	a0,(a6)
	move.l	d7,4(a6)
	move.w	d6,8(a6)
	move.l	a4,12(a6)
	movem.l	(sp)+,d2-d7/a2-a6
	rts
| d2 = number of a point * 8, negative = no more
.Lpoint:
	PEEK
	move.w	0(a3,d0.w),d2
	moveq	#15,d1
	and.w	d2,d1
	beq.s	1f
	asr.w	#1,d2
	DROP	d5
	and.w	#-8,d2
	rts
1:	move.b	TESC-TPOINT+13(a3),d1
	DROP	d5
	RAW9	d5
	lsl.w	#3,d0
	move.w	d0,d2
	rts

| u16 *va_edges(const struct va_edge *e, int n, const struct va_pt *p,
|               u16 *list, const struct va_scr *t)
|   the blitter's registers for the lines of n > 0 edges:
|   BLTCON0, BLTCON1, offset, BLTAPTL, BLTBMOD, BLTAMOD, BLTSIZE, planes.
|   Lines go down, have one dot per row and leave out the last row, so the
|   edges of a shape join up without gaps or double dots.
|   t: word row[256] (offset), long column[320] (BLTCON0 << 16 | offset)
	.globl	va_edges
va_edges:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	move.l	52(sp),d7
	movem.l	56(sp),a1/a4/a5
	lea	512(a5),a6
	subq.w	#1,d7
2:	movem.w	(a0)+,d0-d2		| two points, planes
	move.w	0(a1,d0.w),d4		| x0
	move.w	2(a1,d0.w),d3		| y0
	move.w	0(a1,d1.w),d6		| x1
	move.w	2(a1,d1.w),d5		| y1
	sub.w	d3,d5
	beq.s	8f			| level: no dots
	bpl.s	3f
	add.w	d5,d3
	neg.w	d5
	exg	d4,d6
3:	sub.w	d4,d6			| to the right: columns
	add.w	d3,d3
	move.w	0(a5,d3.w),d3
	add.w	d4,d4
	add.w	d4,d4
	move.l	0(a6,d4.w),d0
	add.w	d0,d3			| offset
	swap	d0
	move.w	d0,(a4)+		| BLTCON0
	tst.w	d6
	bmi.s	5f
	| to the right
	cmp.w	d5,d6
	bge.s	4f
	moveq	#0x03,d0		| mostly down
	bra.s	7f
4:	moveq	#0x13,d0		| mostly right
	bra.s	6f
5:	neg.w	d6
	cmp.w	d5,d6
	bge.s	9f
	moveq	#0x0b,d0		| mostly down, to the left
7:	| d5 = rows > d6 = columns
	move.w	d6,d1
	add.w	d6,d6
	sub.w	d5,d6			| 2 dx - dy
	bpl.s	1f
	or.w	#0x40,d0
1:	move.w	d0,(a4)+		| BLTCON1
	move.w	d3,(a4)+		| offset
	add.w	d6,d6
	move.w	d6,(a4)+		| BLTAPTL = 4 dx - 2 dy
	sub.w	d5,d6
	sub.w	d5,d6
	add.w	d1,d1
	add.w	d1,d1
	move.w	d1,(a4)+		| BLTBMOD = 4 dx
	move.w	d6,(a4)+		| BLTAMOD = 4 dx - 4 dy
	lsl.w	#6,d5
	addq.w	#2,d5
	move.w	d5,(a4)+		| BLTSIZE
	move.w	d2,(a4)+
8:	dbra	d7,2b
	bra.s	.Ldone
9:	moveq	#0x17,d0		| mostly left
6:	| d6 = columns >= d5 = rows
	move.w	d5,d1
	sub.w	d6,d1			| dy - dx <= 0
	beq.s	1f
	or.w	#0x40,d0
1:	move.w	d0,(a4)+
	move.w	d3,(a4)+
	add.w	d1,d1
	add.w	d1,d1
	move.w	d1,(a4)+		| BLTAPTL: the steps down come as late
	add.w	d5,d5			| as possible, so row dy is never reached
	add.w	d5,d5
	move.w	d5,(a4)+		| BLTBMOD = 4 dy
	move.w	d1,(a4)+		| BLTAMOD = 4 dy - 4 dx
	lsl.w	#6,d6
	addq.w	#2,d6
	move.w	d6,(a4)+
	move.w	d2,(a4)+
	dbra	d7,2b
.Ldone:	move.l	a4,a0			| (pointers are returned in a0)
	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void va_lines(const u16 *list, const u16 *end, u8 *planes)
|   draws them; the planes are interleaved, 40 bytes apart
	.globl	va_lines
va_lines:
	movem.l	d2-d7/a2-a6,-(sp)
	movem.l	48(sp),a0/a4/a5
	lea	0xdff000,a6
	move.w	#40,a1
	cmp.l	a4,a0
	bcc.s	9f
1:	movem.w	(a0)+,d0-d7
	lea	0(a5,d2.w),a2
	lsr.w	#1,d7
	bcs.s	3f
2:	add.w	a1,a2			| first plane of the edge
	lsr.w	#1,d7
	bcc.s	2b
3:	swap	d0
	move.w	d1,d0			| BLTCON0, BLTCON1
	swap	d4
	move.w	d5,d4			| BLTBMOD, BLTAMOD
4:	btst	#6,DMACONR(a6)
	bne.s	4b
	move.l	d4,BLTBMOD(a6)
5:	move.l	d0,BLTCON0(a6)		| (the blitter changes them)
	move.l	a2,BLTCPT(a6)
	move.w	d3,BLTAPTL(a6)
	move.l	a2,BLTDPT(a6)
	move.w	d6,BLTSIZE(a6)
	tst.w	d7
	beq.s	8f
6:	add.w	a1,a2			| next plane
	lsr.w	#1,d7
	bcc.s	6b
7:	btst	#6,DMACONR(a6)
	bne.s	7b
	bra.s	5b
8:	cmp.l	a4,a0
	bcs.s	1b
9:	btst	#6,DMACONR(a6)
	bne.s	9b
	movem.l	(sp)+,d2-d7/a2-a6
	rts

| void va_draw(const struct va_edge *e, int n, const struct va_pt *p,
|              u8 *planes, const struct va_scr *t)
|   va_edges and va_lines in one: draws n >= 0 edges and works out each line
|   while the blitter still draws the one before.
	.globl	va_draw
va_draw:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a0
	move.l	52(sp),d7
	movem.l	56(sp),a1/a4/a5
	lea	512(a5),a3
	lea	0xdff000,a6
	subq.w	#1,d7
	bmi	9f
1:	movem.w	(a0)+,d0-d2		| two points, planes
	move.w	0(a1,d0.w),d4		| x0
	move.w	2(a1,d0.w),d3		| y0
	move.w	0(a1,d1.w),d6		| x1
	move.w	2(a1,d1.w),d5		| y1
	sub.w	d3,d5
	beq	8f			| level: no dots
	bpl.s	2f
	add.w	d5,d3
	neg.w	d5
	exg	d4,d6
2:	sub.w	d4,d6			| to the right: columns
	add.w	d3,d3
	move.w	0(a5,d3.w),d3
	add.w	d4,d4
	add.w	d4,d4
	move.l	0(a3,d4.w),d0		| BLTCON0, byte of the row
	add.w	d0,d3
	lea	0(a4,d3.w),a2
	tst.w	d6
	bmi.s	3f
	cmp.w	d5,d6
	bge.s	4f
	move.w	#0x03,d0		| mostly down
	bra.s	5f
3:	neg.w	d6
	cmp.w	d5,d6
	bge.s	3f
	move.w	#0x0b,d0		| mostly down, to the left
5:	| d5 = rows > d6 = columns
	add.w	d6,d6
	move.w	d6,d4
	add.w	d4,d4
	swap	d4			| BLTBMOD = 4 dx
	sub.w	d5,d6			| 2 dx - dy
	bpl.s	2f
	or.w	#0x40,d0
2:	add.w	d6,d6
	move.w	d6,d3			| BLTAPTL = 4 dx - 2 dy
	sub.w	d5,d6
	sub.w	d5,d6
	move.w	d6,d4			| BLTAMOD = 4 dx - 4 dy
	lsl.w	#6,d5
	addq.w	#2,d5			| BLTSIZE
	bra.s	6f
3:	move.w	#0x17,d0		| mostly left
	bra.s	5f
4:	move.w	#0x13,d0		| mostly right
5:	| d6 = columns >= d5 = rows
	move.w	d5,d3
	sub.w	d6,d3			| dy - dx <= 0
	beq.s	2f
	or.w	#0x40,d0
2:	add.w	d3,d3
	add.w	d3,d3			| BLTAPTL, as in va_edges
	add.w	d5,d5
	add.w	d5,d5
	move.w	d5,d4
	swap	d4			| BLTBMOD = 4 dy
	move.w	d3,d4			| BLTAMOD = 4 dy - 4 dx
	lsl.w	#6,d6
	addq.w	#2,d6
	move.w	d6,d5			| BLTSIZE
6:	lsr.w	#1,d2
	bcs.s	3f
2:	lea	40(a2),a2		| first plane of the edge
	lsr.w	#1,d2
	bcc.s	2b
3:	btst	#6,DMACONR(a6)
	bne.s	3b
	move.l	d4,BLTBMOD(a6)
4:	move.l	d0,BLTCON0(a6)		| (the blitter changes them)
	move.l	a2,BLTCPT(a6)
	move.w	d3,BLTAPTL(a6)
	move.l	a2,BLTDPT(a6)
	move.w	d5,BLTSIZE(a6)
	tst.w	d2
	beq.s	8f
2:	lea	40(a2),a2		| next plane
	lsr.w	#1,d2
	bcc.s	2b
7:	btst	#6,DMACONR(a6)
	bne.s	7b
	bra.s	4b
8:	dbra	d7,1b
9:	btst	#6,DMACONR(a6)
	bne.s	9b
	movem.l	(sp)+,d2-d7/a2-a6
	rts
