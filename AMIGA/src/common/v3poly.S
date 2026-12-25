| Polygon loops of the VISU engine: edge setup, small polygons by CPU,
| blit chain of the big ones, back face culling.

	.text

| starts the next blit of v3_blits if the blitter is idle
	.macro	QPOLL
	btst	#6,0xdff002
	bne.s	9f
	tst.w	v3_qn
	beq.s	9f
	bsr	v3_kick
9:
	.endm

| Common part of the edge loops.  In: d0, d1 = x, y of the upper end, d2, d3
| = the lower end, d6 = y1 << 16 | y0 (rows drawn), a2 = v3_rec.
| Out: d0 = x 16.16 at the first row, d2 = step, d1 = first row, d3 = rows
| (branches to \skip if none).  Uses d4, d5.
	.macro	EDGE skip
	move.w	d3,d4
	sub.w	d1,d4			| dy
	swap	d6
	cmp.w	d6,d3
	ble.s	1f
	move.w	d6,d3
1:	swap	d6
	sub.w	d0,d2			| dx
	cmp.w	#64,d4
	bhs.s	2f
	add.w	d4,d4
	muls	0(a2,d4.w),d2		| * 65536 / dy
	bra.s	4f
2:	ext.l	d2			| long edges: exactly
	divs	d4,d2
	move.l	d2,d5
	swap	d5			| remainder
	tst.w	d5
	bpl.s	3f
	subq.w	#1,d2
	add.w	d4,d5
3:	swap	d5
	clr.w	d5
	divu	d4,d5
	swap	d2
	move.w	d5,d2
4:	swap	d0
	move.w	#0x8000,d0
	move.w	d6,d4
	sub.w	d1,d4
	ble.s	5f
	move.w	d2,d5			| starts above: x += step * d4
	mulu	d4,d5
	add.l	d5,d0
	move.l	d2,d5
	swap	d5
	muls	d4,d5
	swap	d5
	clr.w	d5
	add.l	d5,d0
	move.w	d6,d1
5:	sub.w	d1,d3
	ble	\skip
	.endm

| int v3_prep(const u16 *pd, const struct vout *vo, s16 *pt, struct v3box *box)
|   collects a polygon's points on the screen into pt (x, y pairs, the last
|   one also in front of the first) and their bounding box; returns the
|   number of sides.  xmax = 0x7fff: a vertex is in front of the near plane
	.globl	v3_prep
v3_prep:
	movem.l	d2-d6/a2-a3,-(sp)
	movem.l	32(sp),a0-a3
	QPOLL
	moveq	#0,d5
	move.b	1(a0),d5
	addq.l	#6,a0
	move.w	d5,d6
	subq.w	#1,d6
	move.w	#0x7fff,d1		| xmin
	move.w	d1,d3			| ymin
	move.w	d1,d2
	not.w	d2			| xmax
	move.w	d2,d4			| ymax
1:	move.w	(a0)+,d0
	lsl.w	#4,d0
	move.l	12(a1,d0.w),d0
	move.l	d0,(a2)+
	cmp.w	d3,d0
	bge.s	2f
	move.w	d0,d3
2:	cmp.w	d4,d0
	ble.s	3f
	move.w	d0,d4
3:	swap	d0
	cmp.w	d1,d0
	bge.s	4f
	move.w	d0,d1
4:	cmp.w	d2,d0
	ble.s	5f
	move.w	d0,d2
5:	dbra	d6,1b
	movem.w	d1-d4,(a3)
	move.l	-(a2),d1
	move.l	44-4(sp),a2
	move.l	d1,-(a2)
	move.l	d5,d0
	movem.l	(sp)+,d2-d6/a2-a3
	rts

| void v3_edges(const s16 *pt, int n, int y0, int y1, u8 *sc)
|   toggles one pixel per row [y0, y1) for each edge of a polygon in the
|   scratch plane sc (40 bytes per row); x is clamped to 0..319
	.globl	v3_edges
v3_edges:
	movem.l	d2-d7/a2-a4/a6,-(sp)
	move.l	44(sp),a0
	move.l	48(sp),d7
	move.l	56(sp),d6
	swap	d6
	move.w	54(sp),d6
	move.l	60(sp),a3
	lea	v3_rec,a2
	lea	.Lcol(pc),a4
	subq.l	#4,a0
	subq.w	#1,d7
.Le:	QPOLL
	movem.w	(a0),d0-d3
	addq.l	#4,a0
	cmp.w	d1,d3
	beq	.Len
	bgt.s	1f
	exg	d0,d2
	exg	d1,d3
1:	EDGE	.Len
	move.w	d1,d4			| a6 = row d1
	lsl.w	#3,d4
	move.w	d4,d1
	lsl.w	#2,d4
	add.w	d1,d4
	lea	0(a3,d4.w),a6
	| from here 319 - x, so that its low bits are the bit number, and a
	| table has the byte; integer d0, fraction d5, step d2, d1
	move.l	#0x13fffff,d5
	sub.l	d0,d5
	move.l	d5,d0
	swap	d0
	move.w	d2,d1
	swap	d2
	moveq	#0,d4
	cmp.w	#319,-4(a0)
	bhi.s	.Lec
	cmp.w	#319,(a0)
	bhi.s	.Lec
	subq.w	#4,d3
	bmi.s	3f
2:	.irp	o,0,40,80,120
	move.b	0(a4,d0.w),d4
	bchg	d0,\o(a6,d4.w)
	sub.w	d1,d5
	subx.w	d2,d0
	.endr
	lea	160(a6),a6
	subq.w	#4,d3
	bpl.s	2b
3:	addq.w	#4,d3
	beq.s	.Len
	subq.w	#1,d3
4:	move.b	0(a4,d0.w),d4
	bchg	d0,(a6,d4.w)
	sub.w	d1,d5
	subx.w	d2,d0
	lea	40(a6),a6
	dbra	d3,4b
.Len:	dbra	d7,.Le
	movem.l	(sp)+,d2-d7/a2-a4/a6
	rts
	| partly or completely outside
.Lec:	move.w	-4(a0),d4
	cmp.w	(a0),d4
	ble.s	1f
	move.w	(a0),d4
1:	cmp.w	#319,d4			| all right of it?
	bgt.s	.Ler
	move.w	-4(a0),d4
	and.w	(a0),d4
	bmi.s	.Lel			| all left?
	moveq	#0,d4
	subq.w	#1,d3
2:	cmp.w	#319,d0
	bhi.s	4f
	move.b	0(a4,d0.w),d4
	bchg	d0,(a6,d4.w)
	sub.w	d1,d5
	subx.w	d2,d0
	lea	40(a6),a6
	dbra	d3,2b
	dbra	d7,.Le
	bra.s	.Lex
4:	tst.w	d0
	bpl.s	5f
	bchg	#0,39(a6)		| right of the screen
	bra.s	6f
5:	bchg	#7,(a6)			| left
6:	sub.w	d1,d5
	subx.w	d2,d0
	lea	40(a6),a6
	dbra	d3,2b
	dbra	d7,.Le
.Lex:	movem.l	(sp)+,d2-d7/a2-a4/a6
	rts
.Ler:	lea	39(a6),a6
	moveq	#0,d4
	bra.s	1f
.Lel:	moveq	#7,d4
1:	moveq	#40,d5
	subq.w	#1,d3
2:	bchg	d4,(a6)
	add.w	d5,a6
	dbra	d3,2b
	dbra	d7,.Le
	bra.s	.Lex
	.balign	2
.Lcol:	.set	i,319
	.rept	320
	.byte	i>>3
	.set	i,i-1
	.endr

| void v3_small(const struct v3small *a)
|   convex polygons at most two words wide, by CPU:
|   0 points, 4 n, 6 y0, 8 y1 (rows [y0, y1)), 10 x of the first word,
|   12 last x allowed (from there), 14 colour (+ 32: two words wide),
|   16 planes, 20 offset of the first word
	.globl	v3_small
v3_small:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a6
	move.l	(a6),a0
	move.w	8(a6),d6
	swap	d6
	move.w	6(a6),d6
	move.w	4(a6),d7
	lea	v3_ed,a3
	lea	v3_rec,a2
	subq.l	#4,a0
	subq.w	#1,d7
	| x of both edges for each row: those going down in the first word,
	| up in the second
.Ls:	movem.w	(a0),d0-d3
	addq.l	#4,a0
	move.l	a3,a6
	cmp.w	d1,d3
	beq	.Lsn
	bgt.s	1f
	exg	d0,d2
	exg	d1,d3
	addq.l	#2,a6
1:	EDGE	.Lsn
	sub.w	d6,d1
	add.w	d1,d1
	add.w	d1,d1
	add.w	d1,a6
	subq.w	#1,d3
2:	move.l	d0,d4
	swap	d4
	move.w	d4,(a6)
	addq.l	#4,a6
	add.l	d2,d0
	dbra	d3,2b
.Lsn:	dbra	d7,.Ls
	| turned into a mask for each row
	move.l	48(sp),a6
	move.w	8(a6),d7
	sub.w	d6,d7
	subq.w	#1,d7
	move.w	d7,d6
	move.w	10(a6),d4
	move.w	12(a6),d5
	lea	.Llm(pc),a1
	lea	.Lrm(pc),a2
.Lm:	movem.w	(a3),d0-d1
	cmp.w	d0,d1
	bge.s	1f
	exg	d0,d1
1:	sub.w	d4,d0
	bpl.s	2f
	moveq	#0,d0
2:	sub.w	d4,d1
	cmp.w	d5,d1
	ble.s	3f
	move.w	d5,d1
3:	cmp.w	d0,d1
	blt.s	5f
	add.w	d0,d0
	add.w	d0,d0
	add.w	d1,d1
	add.w	d1,d1
	move.l	0(a1,d0.w),d2
	and.l	0(a2,d1.w),d2
4:	move.l	d2,(a3)+
	dbra	d7,.Lm
	bra.s	6f
5:	moveq	#0,d2
	bra.s	4b
	| drawn by a routine for the colour
6:	move.w	14(a6),d0
	move.l	20(a6),d1
	move.l	16(a6),a5
	movem.l	(a5),a0-a4
	add.l	d1,a0
	add.l	d1,a1
	add.l	d1,a2
	add.l	d1,a3
	add.l	d1,a4
	lea	v3_ed,a5
	moveq	#0,d3
	moveq	#40,d5
	add.w	d0,d0
	move.w	.Lct(pc,d0.w),d0
	jmp	.Lct(pc,d0.w)

.Lct:
	.irp	s,0,1
	.irp	c,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	.word	.Lcr\s\()_\c-.Lct
	.endr
	.endr

	.macro	CROUT s, c, sz
.Lcr\s\()_\c:
1:
	.if	\s
	move.l	(a5)+,d0
	.else
	move.w	(a5),d0
	addq.l	#4,a5
	.endif
	.if	\c != 31
	move.l	d0,d1
	not.l	d1
	.endif
	.irp	p,0,1,2,3,4
	.if	(\c>>\p)&1
	or.\sz	d0,0(a\p,d3.w)
	.else
	and.\sz	d1,0(a\p,d3.w)
	.endif
	.endr
	add.w	d5,d3
	dbra	d6,1b
	movem.l	(sp)+,d2-d7/a2-a6
	rts
	.endm

	.irp	c,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
	CROUT	0,\c,w
	CROUT	1,\c,l
	.endr

	.balign	2
.Llm:	.set	i,0
	.rept	32
	.long	0xffffffff>>i
	.set	i,i+1
	.endr
.Lrm:	.set	i,31
	.rept	32
	.long	(0xffffffff<<i)&0xffffffff
	.set	i,i-1
	.endr

| void v3_blits(u8 *src, u8 *last, u8 *const *planes, u32 off, int mod,
|               int size, int color)
|   fills the edges in the scratch plane (src: first word, last: last word
|   of the area), stamps the shape into the 5 planes in the colour and
|   clears the scratch plane.  Only the first blit is started here: the
|   others follow whenever the engine passes a QPOLL with the blitter idle
|   (v3_kick), so that the CPU can prepare the next polygon meanwhile.
|   v3_sync waits for the end.
	.globl	v3_blits
v3_blits:
	bsr	v3_sync			| the previous polygon's
	movem.l	d2-d3/a2/a5,-(sp)
	lea	0xdff000,a5
	move.w	38(sp),d3
	move.w	d3,0x64(a5)		| modulos A, C, D
	move.w	d3,0x60(a5)
	move.w	d3,0x66(a5)
	move.w	42(sp),v3_qsize
	move.l	20(sp),d3
	move.l	28(sp),a1
	move.l	32(sp),d2
	move.l	44(sp),d1
	lea	v3_q,a0
	move.l	a0,v3_qp
	move.l	24(sp),d0
	move.l	#0x09f0000a,(a0)+	| inclusive fill, descending
	move.l	d0,(a0)+
	move.l	d0,(a0)+
	.rept	5
	move.l	(a1)+,a2
	add.l	d2,a2
	move.l	#0x0b0a0000,d0		| D = C & ~A
	lsr.b	#1,d1
	bcc.s	1f
	move.l	#0x0bfa0000,d0		| D = C | A
1:	move.l	d0,(a0)+
	move.l	d3,(a0)+
	move.l	a2,(a0)+
	.endr
	move.l	#0x01000000,(a0)+
	move.l	d3,(a0)+
	move.l	d3,(a0)+
	move.w	#7,v3_qn
	movem.l	(sp)+,d2-d3/a2/a5
	| falls through
| starts the next blit (the blitter is idle and v3_qn > 0), keeps all
| registers
	.globl	v3_kick
v3_kick:
	movem.l	d0-d2/a0-a1,-(sp)
	lea	0xdff000,a1
	move.l	v3_qp,a0
	movem.l	(a0)+,d0-d2
	move.l	a0,v3_qp
	move.l	d0,0x40(a1)
	move.l	d1,0x50(a1)
	move.l	d2,0x48(a1)
	move.l	d2,0x54(a1)
	subq.w	#1,v3_qn
	move.w	v3_qsize,0x58(a1)
	tst.b	2(a1)			| (busy shows up a little late)
	movem.l	(sp)+,d0-d2/a0-a1
	rts

| void v3_sync(void): waits until all blits are done
	.globl	v3_sync
v3_sync:
1:	btst	#6,0xdff002
	bne.s	1b
	tst.w	v3_qn
	beq.s	2f
	bsr	v3_kick
	bra.s	1b
2:	rts

	.lcomm	v3_q,84
	.lcomm	v3_qp,4
	.lcomm	v3_qsize,2
	.globl	v3_qn
	.comm	v3_qn,2

| int v3_cull(struct v3cull *a)
|   0 list (count, polygon offsets), 4 polygons, 8 normals, 12 vertices,
|   16 out: visible polygons, 20 vertex stamps, 24 out: vertices to
|   transform (updated), 28 stamp, 30 camera x, y, z (16 bits)
|   returns the number of visible polygons, or -1 when the numbers do not
|   fit in 16 bits (nothing is lost: vertices listed so far are stamped)
	.globl	v3_cull
v3_cull:
	movem.l	d2-d7/a2-a6,-(sp)
	move.l	48(sp),a6
	lea	-8(sp),sp
	move.w	30(a6),(sp)
	move.l	32(a6),2(sp)
	move.w	28(a6),d6
	movem.l	(a6),a0-a5
	move.l	a1,d5
	move.l	24(a6),a6
	move.w	(a0)+,d7
	bra	.Lcn
.Lcp:	moveq	#0,d0
	move.w	(a0)+,d0
	add.l	d0,d0
	move.l	d5,a1
	add.l	d0,a1
	btst	#1,(a1)			| two sided
	bne.s	.Lvis
	move.w	4(a1),d1		| normal
	move.w	d1,d2
	add.w	d1,d1
	add.w	d2,d1
	add.w	d1,d1
	movem.w	0(a2,d1.w),d1-d3
	move.w	6(a1),d0		| first vertex
	move.w	d0,d4
	add.w	d0,d0
	add.w	d4,d0
	add.w	d0,d0
	move.w	0(a3,d0.w),d4
	sub.w	(sp),d4
	bvs.s	.Lbig
	muls	d4,d1
	move.w	2(a3,d0.w),d4
	sub.w	2(sp),d4
	bvs.s	.Lbig
	muls	d4,d2
	add.l	d2,d1
	move.w	4(a3,d0.w),d4
	sub.w	4(sp),d4
	bvs.s	.Lbig
	muls	d4,d3
	add.l	d3,d1
	bpl.s	.Lcn
.Lvis:	move.l	a1,(a4)+
	QPOLL
	moveq	#0,d0
	move.b	1(a1),d0
	addq.l	#6,a1
	bra.s	3f
1:	move.w	(a1)+,d1
	move.w	d1,d2
	add.w	d2,d2
	cmp.w	0(a5,d2.w),d6
	beq.s	3f
	move.w	d6,0(a5,d2.w)
	move.w	d1,(a6)+
3:	dbra	d0,1b
.Lcn:	dbra	d7,.Lcp
	lea	8(sp),sp
	move.l	48(sp),a1
	move.l	a6,24(a1)
	move.l	a4,d0
	sub.l	16(a1),d0
	asr.l	#2,d0
	movem.l	(sp)+,d2-d7/a2-a6
	rts
.Lbig:	lea	8(sp),sp
	move.l	48(sp),a1
	move.l	a6,24(a1)
	moveq	#-1,d0
	movem.l	(sp)+,d2-d7/a2-a6
	rts
