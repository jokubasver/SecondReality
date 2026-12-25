| Inner loops of the glenz objects (glenz.c).

	.text

| void gl_project(const s16 *v, struct pt *p, struct va_pt *va, int floor,
|                 s16 *box)
|   14 corners x, y, z (y already 213/256 as high as x): p = x, y on the
|   screen, va = the same for the line drawer (if it is on the screen),
|   box = lowest x, highest x, lowest y, highest y.  z > 2048; y <= floor.
	.globl	gl_project
gl_project:
	movem.l	d2-d7/a2-a5,-(sp)
	movem.l	44(sp),a0-a2
	move.l	56(sp),a3
	move.w	#32767,d4
	move.w	#-32768,d5
	move.w	d4,d6
	move.w	d5,a4
	moveq	#13,d7
1:	movem.w	(a0)+,d0-d2
	cmp.w	a3,d1
	ble.s	2f
	move.w	a3,d1
2:	move.l	#1<<26,d3
	divu	d2,d3
	muls	d3,d0			| x * 256 / z
	swap	d0
	asr.w	#2,d0
	add.w	#160,d0
	muls	d3,d1
	swap	d1
	asr.w	#2,d1
	add.w	#130,d1
	move.w	d0,(a1)+
	move.w	d1,(a1)+
	cmp.w	d4,d0
	bge.s	3f
	move.w	d0,d4
3:	cmp.w	d5,d0
	ble.s	4f
	move.w	d0,d5
4:	cmp.w	d6,d1
	bge.s	5f
	move.w	d1,d6
5:	cmp.w	a4,d1
	ble.s	6f
	move.w	d1,a4
6:	lsl.w	#7,d0
	move.w	d0,(a2)+
	lsl.w	#8,d1
	move.w	d1,(a2)+
	addq.l	#4,a2
	dbra	d7,1b
	move.l	60(sp),a0
	move.w	d4,(a0)+
	move.w	d5,(a0)+
	move.w	d6,(a0)+
	move.w	a4,(a0)+
	movem.l	(sp)+,d2-d7/a2-a5
	rts

| void gl_faces(const s16 *f, const struct pt *p, s16 *area)
|   twice the area of 24 triangles on the screen / 128, or -1 if they are
|   seen from behind; f: three offsets into p each
	.globl	gl_faces
gl_faces:
	movem.l	d2-d6/a2-a3,-(sp)
	movem.l	32(sp),a0-a2
	lea	48(a2),a3
1:	movem.w	(a0)+,d0-d2
	movem.w	0(a1,d0.w),d3-d4
	movem.w	0(a1,d1.w),d5-d6
	movem.w	0(a1,d2.w),d0-d1
	sub.w	d3,d5
	sub.w	d4,d6
	sub.w	d3,d0
	sub.w	d4,d1
	muls	d1,d5
	muls	d0,d6
	sub.l	d6,d5
	bmi.s	2f
	lsr.l	#7,d5
	move.w	d5,(a2)+
	cmp.l	a3,a2
	bcs.s	1b
	bra.s	3f
2:	move.w	#-1,(a2)+
	cmp.l	a3,a2
	bcs.s	1b
3:	movem.l	(sp)+,d2-d6/a2-a3
	rts

| struct va_edge *gl_edges(const s16 *e, const u8 *planes, struct va_edge *to)
|   the edges whose two faces have different colours (planes[face]); e: 36
|   times point, point (offsets), face, face
	.globl	gl_edges
gl_edges:
	movem.l	d2-d5/a2,-(sp)
	movem.l	24(sp),a0-a2
	moveq	#35,d5
1:	movem.w	(a0)+,d0-d3
	moveq	#0,d4
	move.b	0(a1,d2.w),d4
	move.b	0(a1,d3.w),d2
	eor.b	d2,d4
	beq.s	2f
	move.w	d0,(a2)+
	move.w	d1,(a2)+
	move.w	d4,(a2)+
2:	dbra	d5,1b
	move.l	a2,a0
	movem.l	(sp)+,d2-d5/a2
	rts

| void gl_sort(const s16 *area, const u8 *blue, u8 *planes, u16 *white_list,
|              u16 *blue_list, u16 **ends, int far)
|   For the 24 faces: seen from behind (area < 0): planes[face] = blue ? 4 : 0.
|   Else level << 8 | face goes into the list for its tint, brightest first;
|   level = area, or area * 3 / 4 if far, up to 63.  0xffff is before each
|   list; ends: where they end.
	.globl	gl_sort
gl_sort:
	movem.l	d2-d7/a2-a5,-(sp)
	movem.l	44(sp),a0-a4
	move.l	68(sp),d5
	moveq	#63,d4
	moveq	#0,d7
1:	move.b	(a1)+,d3
	move.w	(a0)+,d0
	bpl.s	2f
	lsl.b	#2,d3
	move.b	d3,(a2)+
	bra.s	7f
2:	addq.l	#1,a2
	tst.w	d5
	beq.s	3f
	lsr.w	#1,d0
	move.w	d0,d1
	lsr.w	#1,d1
	add.w	d1,d0
3:	cmp.w	d4,d0
	bls.s	4f
	move.w	d4,d0
4:	lsl.w	#8,d0
	move.b	d7,d0
	tst.b	d3
	bne.s	5f
	move.l	a3,a5
	addq.l	#2,a3
	bra.s	6f
5:	move.l	a4,a5
	addq.l	#2,a4
6:	move.w	-(a5),d1
	cmp.w	d0,d1
	bcc.s	8f
	move.w	d1,2(a5)
	bra.s	6b
8:	move.w	d0,2(a5)
7:	addq.w	#1,d7
	cmp.w	#24,d7
	bne.s	1b
	move.l	64(sp),a0
	move.l	a3,(a0)+
	move.l	a4,(a0)+
	movem.l	(sp)+,d2-d7/a2-a5
	rts

| u32 gl_split(const u16 *list, int n, u16 *out)
|   One or two colours for n > 0 faces, in the order of their levels (upper
|   bytes): errors count as much as the area, so the weight is level + 1.
|   out: the level for all; where to split best, the levels of both parts.
|   Returns what the split gains.
	.globl	gl_split
gl_split:
	movem.l	d2-d7/a2-a4,-(sp)
	move.l	40(sp),a0
	move.l	44(sp),d7
	move.w	d7,a4
	subq.w	#1,d7
	moveq	#0,d2			| sums: weights
	moveq	#0,d3			| weight * level
	move.l	a0,a1
	move.w	d7,d6
1:	moveq	#0,d0
	move.b	(a1),d0
	addq.l	#2,a1
	add.w	d0,d2
	addq.w	#1,d2
	move.w	d0,d1
	mulu	d0,d0
	add.w	d1,d0
	add.w	d0,d3
	dbra	d6,1b
	move.l	d3,d0
	divu	d2,d0
	move.l	48(sp),a1
	move.w	d0,(a1)+
	move.w	d0,d6			| no split
	swap	d6
	mulu	d3,d0
	move.l	d0,a2			| best so far
	move.l	d0,d5			| without a split
	move.l	d6,a3			| levels
	moveq	#0,d0			| the first part
	moveq	#0,d1
	bra.s	4f
2:	moveq	#0,d4
	move.b	(a0),d4
	addq.l	#2,a0
	add.w	d4,d0
	addq.w	#1,d0
	move.w	d4,d6
	mulu	d4,d4
	add.w	d6,d4
	add.w	d4,d1
	cmp.b	(a0),d6
	beq.s	4f			| not between equal ones
	moveq	#0,d4
	move.w	d1,d4
	divu	d0,d4
	move.w	d4,d6
	swap	d6
	mulu	d1,d4
	move.l	d4,-(sp)
	sub.w	d0,d2
	sub.w	d1,d3
	moveq	#0,d4
	move.w	d3,d4
	divu	d2,d4
	move.w	d4,d6
	mulu	d3,d4
	add.w	d0,d2
	add.w	d1,d3
	add.l	(sp)+,d4
	cmp.l	a2,d4
	bls.s	4f
	move.l	d4,a2
	move.l	d6,a3
	move.w	d7,a4			| parts from the end
	addq.l	#1,a4
4:	dbra	d7,2b
	move.l	44(sp),d0
	cmp.l	d5,a2
	beq.s	5f
	sub.w	a4,d0
5:	move.w	d0,(a1)+
	move.l	a3,(a1)+
	move.l	a2,d0
	sub.l	d5,d0
	movem.l	(sp)+,d2-d7/a2-a4
	rts
