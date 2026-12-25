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

| void va_points(struct va_pt *p, struct va_scr *s, int n, int adv, const u16 *row)
|   moves n > 0 points on by adv (0 to 2) fields and works out where they
|   are on the screen: y, x, offset of the word, BLTCON0
	.macro	POINTS adv
	.if	\adv == 0
1:	movem.w	(a0)+,d0-d1
	addq.l	#4,a0
	.else
1:	movem.w	(a0)+,d0-d3		| x, y (1/64 pixel), change per field
	add.w	d2,d0
	add.w	d3,d1
	.if	\adv > 1
	add.w	d2,d0
	add.w	d3,d1
	.endif
	move.w	d0,-8(a0)
	move.w	d1,-6(a0)
	.endif
	add.w	d5,d0
	add.w	d5,d1
	asr.w	#6,d0
	asr.w	#6,d1
	move.w	d1,(a1)+
	move.w	d0,(a1)+
	add.w	d1,d1
	move.w	0(a2,d1.w),d1
	move.w	d0,d2
	lsr.w	#4,d0
	add.w	d0,d0
	add.w	d0,d1
	move.w	d1,(a1)+
	ror.w	#4,d2
	and.w	d6,d2
	or.w	d7,d2
	move.w	d2,(a1)+
	dbra	d4,1b
	.endm

	.globl	va_points
va_points:
	movem.l	d2-d7/a2,-(sp)
	movem.l	32(sp),a0-a1
	move.l	40(sp),d4
	move.l	44(sp),d0
	move.l	48(sp),a2
	subq.w	#1,d4
	moveq	#32,d5
	move.w	#0xf000,d6
	move.w	#0x0b4a,d7
	tst.w	d0
	beq	.Lnone
	subq.w	#1,d0
	bne	.Ltwo
	POINTS	1
	movem.l	(sp)+,d2-d7/a2
	rts
.Lnone:	POINTS	0
	movem.l	(sp)+,d2-d7/a2
	rts
.Ltwo:	POINTS	2
	movem.l	(sp)+,d2-d7/a2
	rts

| u16 *va_edges(const struct va_edge *e, int n, const struct va_scr *s, u16 *list)
|   the blitter's registers for the lines of n > 0 edges:
|   BLTCON0, BLTCON1, offset, BLTAPTL, BLTBMOD, BLTAMOD, BLTSIZE, planes.
|   Lines go down, have one dot per row and leave out the last row, so the
|   edges of a shape join up without gaps or double dots.
	.globl	va_edges
va_edges:
	movem.l	d2-d7/a2-a4,-(sp)
	move.l	40(sp),a0
	move.l	44(sp),d7
	move.l	48(sp),a1
	move.l	52(sp),a4
	subq.w	#1,d7
2:	movem.w	(a0)+,d0-d2		| two points, planes
	lea	0(a1,d0.w),a2
	lea	0(a1,d1.w),a3
	movem.w	(a2),d3-d4		| y0, x0
	movem.w	(a3),d5-d6		| y1, x1
	sub.w	d3,d5
	beq.s	8f			| level: no dots
	bpl.s	3f
	neg.w	d5
	exg	d4,d6
	move.l	a3,a2
3:	move.w	6(a2),(a4)+		| BLTCON0
	sub.w	d4,d6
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
	move.w	d6,d3
	add.w	d6,d6
	sub.w	d5,d6			| 2 dx - dy
	bpl.s	1f
	or.w	#0x40,d0
1:	move.w	d0,(a4)+		| BLTCON1
	move.w	4(a2),(a4)+		| offset
	add.w	d6,d6
	move.w	d6,(a4)+		| BLTAPTL = 4 dx - 2 dy
	sub.w	d5,d6
	sub.w	d5,d6
	add.w	d3,d3
	add.w	d3,d3
	move.w	d3,(a4)+		| BLTBMOD = 4 dx
	move.w	d6,(a4)+		| BLTAMOD = 4 dx - 4 dy
	lsl.w	#6,d5
	addq.w	#2,d5
	move.w	d5,(a4)+		| BLTSIZE
	move.w	d2,(a4)+
8:	dbra	d7,2b
	bra.s	.Ldone
9:	moveq	#0x17,d0		| mostly left
6:	| d6 = columns >= d5 = rows
	move.w	d5,d3
	sub.w	d6,d3			| dy - dx <= 0
	beq.s	1f
	or.w	#0x40,d0
1:	move.w	d0,(a4)+
	move.w	4(a2),(a4)+
	add.w	d3,d3
	add.w	d3,d3
	move.w	d3,(a4)+		| BLTAPTL: the steps down come as late
	add.w	d5,d5			| as possible, so row dy is never reached
	add.w	d5,d5
	move.w	d5,(a4)+		| BLTBMOD = 4 dy
	move.w	d3,(a4)+		| BLTAMOD = 4 dy - 4 dx
	lsl.w	#6,d6
	addq.w	#2,d6
	move.w	d6,(a4)+
	move.w	d2,(a4)+
	dbra	d7,2b
.Ldone:	move.l	a4,a0			| (pointers are returned in a0)
	movem.l	(sp)+,d2-d7/a2-a4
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
