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

| Points: struct va_pt { u32 pos, speed; }, x in the upper word (1/128 pixel),
| y in the lower one (1/256 pixel), both plus half a pixel; one addition
| moves both.

| void va_points(struct va_pt *p, int n, int adv)
|   moves n > 0 points (and up to 3 more) on by adv (1 or 2) fields
	.globl	va_points
va_points:
	move.l	4(sp),a0
	move.l	8(sp),d1
	addq.w	#3,d1
	lsr.w	#2,d1
	subq.w	#1,d1
	cmp.w	#1,14(sp)
	bne.s	2f
1:	.rept	4
	move.l	(a0)+,d0
	add.l	(a0)+,d0
	move.l	d0,-8(a0)
	.endr
	dbra	d1,1b
	rts
2:	.rept	4
	move.l	(a0)+,d0
	move.l	(a0)+,a1
	add.l	a1,d0
	add.l	a1,d0
	move.l	d0,-8(a0)
	.endr
	dbra	d1,2b
	rts

| const u8 *va_moves(const u8 *s, struct va_pt *p, u16 *way, int n,
|                    const struct va_tab *t)
|   A new key frame: the n > 0 points have arrived, which rounds them to
|   whole pixels, and get their way to the next one.  Per point a byte: 0 = as
|   before, x << 4 | y = change, 0x88 = x, y follow (+ 128).
|   way: (x + 128) << 8 | y + 128; t: long speed_x[256], speed_y[256],
|   word change[256] by the byte of the stream
	.globl	va_moves
va_moves:
	movem.l	d2-d7/a2-a5,-(sp)
	movem.l	44(sp),a0-a2
	move.l	56(sp),d5
	move.l	60(sp),a3		| speed_x
	lea	1024(a3),a4		| speed_y
	lea	1024(a4),a5		| change
	move.l	#0xff80ff00,d6
	move.l	#0x00400080,d7
	subq.w	#1,d5
	moveq	#0,d4
1:	move.b	(a0)+,d4
	bne.s	3f
	addq.l	#2,a2
2:	move.l	(a1),d1
	and.l	d6,d1
	or.l	d7,d1
	move.l	d1,(a1)
	addq.l	#8,a1
	dbra	d5,1b
	bra.s	9f
3:	cmp.b	#0x88,d4
	beq.s	5f
	add.w	d4,d4
	move.w	(a2),d0
	add.w	0(a5,d4.w),d0
	moveq	#0,d4
4:	move.w	d0,(a2)
	moveq	#0,d1
	moveq	#0,d2
	move.b	(a2)+,d1
	move.b	(a2)+,d2
	add.w	d1,d1
	add.w	d1,d1
	add.w	d2,d2
	add.w	d2,d2
	move.l	0(a3,d1.w),d0
	add.l	0(a4,d2.w),d0
	move.l	d0,4(a1)
	bra.s	2b
5:	move.b	(a0)+,d0
	lsl.w	#8,d0
	move.b	(a0)+,d0
	bra.s	4b
9:	movem.l	(sp)+,d2-d7/a2-a5	| (pointers are returned in a0)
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
	lea	0(a1,d0.w),a2
	lea	0(a1,d1.w),a3
	moveq	#0,d3
	moveq	#0,d5
	move.w	(a2)+,d4		| x0
	move.b	(a2),d3			| y0
	move.w	(a3)+,d6		| x1
	move.b	(a3),d5			| y1
	lsr.w	#7,d4
	lsr.w	#7,d6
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
	moveq	#0,d3
	moveq	#0,d5
	move.w	0(a1,d0.w),d4		| x0
	move.b	2(a1,d0.w),d3		| y0
	move.w	0(a1,d1.w),d6		| x1
	move.b	2(a1,d1.w),d5		| y1
	lsr.w	#7,d4
	lsr.w	#7,d6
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
